/*
 * DataClonePro - Icon Button Helper
 * Copyright (C) 2026
 */

#ifndef ICONBUTTON_H
#define ICONBUTTON_H

#include <QPushButton>
#include <QApplication>
#include <QStyle>
#include <QIcon>
#include <QPixmap>
#include <QPainter>
#include <QPainterPath>
#include <cmath>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

  
class IconButton
{
public:
      
    static QPushButton* create(QWidget* parent, 
                               QStyle::StandardPixmap icon,
                               const QString& tooltip,
                               int size = 32,
                               int iconSize = 20)
    {
        if (!parent) return nullptr;
        QPushButton* btn = new QPushButton(parent);
        btn->setFixedSize(size, size);
        btn->setToolTip(tooltip);
        
        btn->setIcon((parent ? parent->style() : QApplication::style())->standardIcon(icon));
        btn->setIconSize(QSize(iconSize, iconSize));
        applyStyle(btn);
        return btn;
    }
    
      
    static QPushButton* createWithText(QWidget* parent,
                                       QStyle::StandardPixmap icon,
                                       const QString& text,
                                       const QString& tooltip,
                                       int iconSize = 16)
    {
        QPushButton* btn = new QPushButton(text, parent);
        btn->setToolTip(tooltip);
        
        btn->setIcon((parent ? parent->style() : QApplication::style())->standardIcon(icon));
        btn->setIconSize(QSize(iconSize, iconSize));
        applyStyleWithText(btn);
        return btn;
    }
    
      
    static QPushButton* create(QWidget* parent,
                               const QIcon& icon,
                               const QString& tooltip,
                               int size = 32,
                               int iconSize = 20)
    {
        QPushButton* btn = new QPushButton(parent);
        btn->setFixedSize(size, size);
        btn->setToolTip(tooltip);
        btn->setIcon(icon);
        btn->setIconSize(QSize(iconSize, iconSize));
        applyStyle(btn);
        return btn;
    }
    
      
    static QIcon createGearIcon(int size = 20, const QColor& color = QColor(200, 200, 200))
    {
        const int scale = 4;
        const int hSize = size * scale;
        QPixmap pixmap(hSize, hSize);
        pixmap.setDevicePixelRatio(scale);
        pixmap.fill(Qt::transparent);
        
        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        
        double s = static_cast<double>(size);
        QPen pen(color);
        pen.setWidthF(s * 0.05);
        painter.setPen(pen);
        painter.setBrush(color);
        
        double centerX = s / 2.0;
        double centerY = s / 2.0;
        double outerRadius = s * 0.42;
        double midRadius = s * 0.32;
        double innerRadius = s * 0.15;
        int teeth = 6;
        
        QPainterPath path;
        
        for (int i = 0; i < teeth; ++i) {
            double baseAngle = (i * 2.0 * M_PI / teeth) - M_PI / 2;
            double toothWidth = M_PI / teeth * 0.5;
            
            double a1 = baseAngle - toothWidth;
            double a2 = baseAngle + toothWidth;
            double a3 = baseAngle + toothWidth;
            double a4 = baseAngle + (2.0 * M_PI / teeth) - toothWidth;
            
            if (i == 0) {
                path.moveTo(centerX + outerRadius * cos(a1), centerY + outerRadius * sin(a1));
            }
            
            path.lineTo(centerX + outerRadius * cos(a2), centerY + outerRadius * sin(a2));
            path.lineTo(centerX + midRadius * cos(a3), centerY + midRadius * sin(a3));
            path.lineTo(centerX + midRadius * cos(a4), centerY + midRadius * sin(a4));
            double nextA1 = ((i + 1) * 2.0 * M_PI / teeth) - M_PI / 2 - toothWidth;
            path.lineTo(centerX + outerRadius * cos(nextA1), centerY + outerRadius * sin(nextA1));
        }
        path.closeSubpath();
        
        path.addEllipse(QPointF(centerX, centerY), innerRadius, innerRadius);
        
        painter.drawPath(path);
        painter.end();
        
        return QIcon(pixmap);
    }
    
      
    static QIcon createBellIcon(int size = 20, const QColor& color = QColor(200, 200, 200))
    {
        const int scale = 4;
        const int hSize = size * scale;
        QPixmap pixmap(hSize, hSize);
        pixmap.setDevicePixelRatio(scale);
        pixmap.fill(Qt::transparent);

        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);

        double s = static_cast<double>(size);
        QPen pen(color);
        pen.setWidthF(s * 0.06);
        pen.setCapStyle(Qt::RoundCap);
        pen.setJoinStyle(Qt::RoundJoin);
        painter.setPen(pen);
        painter.setBrush(Qt::NoBrush);

        double cx = s / 2.0;

        
        double bellTop = s * 0.15;
        double bellBottom = s * 0.72;
        double bellWidth = s * 0.32;

        QPainterPath bellPath;
        bellPath.moveTo(cx - bellWidth, bellBottom);
        bellPath.quadTo(cx - bellWidth, bellTop, cx, bellTop);
        bellPath.quadTo(cx + bellWidth, bellTop, cx + bellWidth, bellBottom);

        painter.drawPath(bellPath);

        
        double mouthY = bellBottom;
        double mouthHalf = bellWidth + s * 0.06;
        painter.drawLine(QPointF(cx - mouthHalf, mouthY), QPointF(cx + mouthHalf, mouthY));

        
        double clapperRadius = s * 0.06;
        double clapperY = mouthY + clapperRadius + s * 0.04;
        painter.drawEllipse(QPointF(cx, clapperY), clapperRadius, clapperRadius);

        
        double knobRadius = s * 0.05;
        double knobY = bellTop - knobRadius * 0.5;
        painter.drawEllipse(QPointF(cx, knobY), knobRadius, knobRadius);

        painter.end();
        return QIcon(pixmap);
    }

      
    static QIcon createFolderIcon(int size = 16, const QColor& color = QColor(200, 200, 200))
    {
        const int scale = 4;
        const int hSize = size * scale;
        QPixmap pixmap(hSize, hSize);
        pixmap.setDevicePixelRatio(scale);
        pixmap.fill(Qt::transparent);
        
        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        
        double s = static_cast<double>(size);
        QPen pen(color);
        pen.setWidthF(s * 0.06);
        pen.setJoinStyle(Qt::RoundJoin);
        painter.setPen(pen);
        painter.setBrush(Qt::NoBrush);
        
        double margin = s * 0.12;
        double tabHeight = s * 0.18;
        double tabWidth = s * 0.35;
        double cornerRadius = s * 0.08;
        
        QPainterPath path;
        
        path.moveTo(margin + cornerRadius, s - margin);
        path.lineTo(s - margin - cornerRadius, s - margin);
        path.quadTo(s - margin, s - margin, s - margin, s - margin - cornerRadius);
        path.lineTo(s - margin, margin + tabHeight + cornerRadius);
        path.quadTo(s - margin, margin + tabHeight, s - margin - cornerRadius, margin + tabHeight);
        path.lineTo(margin + tabWidth + cornerRadius, margin + tabHeight);
        path.lineTo(margin + tabWidth, margin + cornerRadius);
        path.quadTo(margin + tabWidth, margin, margin + tabWidth - cornerRadius, margin);
        path.lineTo(margin + cornerRadius, margin);
        path.quadTo(margin, margin, margin, margin + cornerRadius);
        path.lineTo(margin, s - margin - cornerRadius);
        path.quadTo(margin, s - margin, margin + cornerRadius, s - margin);
        
        painter.drawPath(path);
        painter.end();
        
        return QIcon(pixmap);
    }
    
      
    static QIcon createRemoveIcon(int size = 16, const QColor& color = QColor(200, 200, 200))
    {
        const int scale = 4;
        const int hSize = size * scale;
        QPixmap pixmap(hSize, hSize);
        pixmap.setDevicePixelRatio(scale);
        pixmap.fill(Qt::transparent);
        
        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        
        double s = static_cast<double>(size);
        QPen pen(color);
        pen.setWidthF(s * 0.12);
        pen.setCapStyle(Qt::RoundCap);
        painter.setPen(pen);
        
        double margin = s * 0.25;
        
        painter.drawLine(QPointF(margin, margin), QPointF(s - margin, s - margin));
        painter.drawLine(QPointF(s - margin, margin), QPointF(margin, s - margin));
        painter.end();
        
        return QIcon(pixmap);
    }
    
      
    static QIcon createPlusIcon(int size = 16, const QColor& color = QColor(200, 200, 200))
    {
        const int scale = 4;
        const int hSize = size * scale;
        QPixmap pixmap(hSize, hSize);
        pixmap.setDevicePixelRatio(scale);
        pixmap.fill(Qt::transparent);
        
        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        
        double s = static_cast<double>(size);
        QPen pen(color);
        pen.setWidthF(s * 0.12);
        pen.setCapStyle(Qt::RoundCap);
        painter.setPen(pen);
        
        double margin = s * 0.2;
        double center = s / 2.0;
        
        painter.drawLine(QPointF(center, margin), QPointF(center, s - margin));
        painter.drawLine(QPointF(margin, center), QPointF(s - margin, center));
        painter.end();
        
        return QIcon(pixmap);
    }
    
      
    static QIcon createMinusIcon(int size = 16, const QColor& color = QColor(200, 200, 200))
    {
        const int scale = 4;
        const int hSize = size * scale;
        QPixmap pixmap(hSize, hSize);
        pixmap.setDevicePixelRatio(scale);
        pixmap.fill(Qt::transparent);
        
        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        
        double s = static_cast<double>(size);
        QPen pen(color);
        pen.setWidthF(s * 0.12);
        pen.setCapStyle(Qt::RoundCap);
        painter.setPen(pen);
        
        double margin = s * 0.2;
        double center = s / 2.0;
        
        painter.drawLine(QPointF(margin, center), QPointF(s - margin, center));
        painter.end();
        
        return QIcon(pixmap);
    }
    
      
    static QIcon createTaskIcon(int size = 16, const QColor& color = QColor(200, 200, 200))
    {
        const int scale = 4;
        const int hSize = size * scale;
        QPixmap pixmap(hSize, hSize);
        pixmap.setDevicePixelRatio(scale);
        pixmap.fill(Qt::transparent);
        
        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        
        double s = static_cast<double>(size);
        QPen pen(color);
        pen.setWidthF(s * 0.06);
        pen.setJoinStyle(Qt::RoundJoin);
        painter.setPen(pen);
        painter.setBrush(Qt::NoBrush);
        
        double margin = s * 0.1;
        double foldSize = s * 0.25;
        
        QPainterPath path;
        path.moveTo(margin, margin);
        path.lineTo(s - margin - foldSize, margin);
        path.lineTo(s - margin, margin + foldSize);
        path.lineTo(s - margin, s - margin);
        path.lineTo(margin, s - margin);
        path.closeSubpath();
        
        path.moveTo(s - margin - foldSize, margin);
        path.lineTo(s - margin - foldSize, margin + foldSize);
        path.lineTo(s - margin, margin + foldSize);
        
        painter.drawPath(path);
        
        
        pen.setWidthF(s * 0.06);
        painter.setPen(pen);
        double plusSize = s * 0.25;
        double centerX = s * 0.45;
        double centerY = s * 0.55;
        painter.drawLine(QPointF(centerX, centerY - plusSize/2), QPointF(centerX, centerY + plusSize/2));
        painter.drawLine(QPointF(centerX - plusSize/2, centerY), QPointF(centerX + plusSize/2, centerY));
        painter.end();
        
        return QIcon(pixmap);
    }
    
      
    static QIcon createPlayIcon(int size = 16, const QColor& color = QColor(200, 200, 200))
    {
        const int scale = 4;
        const int hSize = size * scale;

        QPixmap pixmap(hSize, hSize);
        pixmap.setDevicePixelRatio(scale);
        pixmap.fill(Qt::transparent);

        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);

        double s = static_cast<double>(size);
        painter.setPen(Qt::NoPen);
        painter.setBrush(color);

        double margin = s * 0.20;
        double triLeft = margin;
        double triRight = s - margin;
        double centerY = s / 2.0;
        double halfH = (s - 2 * margin) * 0.5;

        QPainterPath path;
        path.moveTo(triLeft, centerY - halfH);
        path.lineTo(triRight, centerY);
        path.lineTo(triLeft, centerY + halfH);
        path.closeSubpath();

        painter.drawPath(path);
        painter.end();

        return QIcon(pixmap);
    }

      
    static QIcon createPauseIcon(int size = 16, const QColor& color = QColor(200, 200, 200))
    {
        const int scale = 4;
        const int hSize = size * scale;

        QPixmap pixmap(hSize, hSize);
        pixmap.setDevicePixelRatio(scale);
        pixmap.fill(Qt::transparent);

        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);

        double s = static_cast<double>(size);
        painter.setPen(Qt::NoPen);
        painter.setBrush(color);

        double margin = s * 0.20;
        double barWidth = s * 0.14;
        double barHeight = s - 2 * margin;
        double gap = s * 0.12;
        double leftX = (s - 2 * barWidth - gap) / 2.0;

        painter.drawRoundedRect(QRectF(leftX, margin, barWidth, barHeight),
                                barWidth * 0.3, barWidth * 0.3);
        painter.drawRoundedRect(QRectF(leftX + barWidth + gap, margin, barWidth, barHeight),
                                barWidth * 0.3, barWidth * 0.3);
        painter.end();

        return QIcon(pixmap);
    }

      
    static QIcon createResumeIcon(int size = 16, const QColor& color = QColor(200, 200, 200))
    {
        
        const int scale = 4;
        const int hSize = size * scale;
        
        QPixmap pixmap(hSize, hSize);
        pixmap.setDevicePixelRatio(scale);
        pixmap.fill(Qt::transparent);
        
        
        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        
        double s = static_cast<double>(size);
        QPen pen(color);
        pen.setWidthF(s * 0.12);
        pen.setCapStyle(Qt::RoundCap);
        painter.setPen(pen);
        painter.setBrush(color);
        
        double margin = s * 0.15;
        
        
        painter.drawLine(QPointF(margin, margin + s * 0.05), 
                         QPointF(margin, s - margin - s * 0.05));
        
        
        double triLeft = margin + s * 0.2;
        double triRight = s - margin;
        double centerY = s / 2.0;
        double halfH = (s - 2 * margin) * 0.45;
        
        QPainterPath path;
        path.moveTo(triLeft, centerY - halfH);
        path.lineTo(triRight, centerY);
        path.lineTo(triLeft, centerY + halfH);
        path.closeSubpath();
        
        painter.setPen(Qt::NoPen);
        painter.drawPath(path);
        painter.end();
        
        return QIcon(pixmap);
    }
    
      
    static QIcon createRestartIcon(int size = 16, const QColor& color = QColor(200, 200, 200))
    {
        
        const int scale = 4;
        const int hSize = size * scale;
        
        QPixmap pixmap(hSize, hSize);
        pixmap.setDevicePixelRatio(scale);
        pixmap.fill(Qt::transparent);
        
        
        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        
        double s = static_cast<double>(size);
        QPen pen(color);
        pen.setWidthF(s * 0.12);
        pen.setCapStyle(Qt::RoundCap);
        painter.setPen(pen);
        painter.setBrush(Qt::NoBrush);
        
        double cx = s / 2.0;
        double cy = s / 2.0;
        double r = s * 0.38;
        
        
        QRectF arcRect(cx - r, cy - r, r * 2, r * 2);
        painter.drawArc(arcRect, 60 * 16, 300 * 16);
        
        
        double arrowAngle = 60.0 * M_PI / 180.0;
        double ax = cx + r * cos(arrowAngle);
        double ay = cy - r * sin(arrowAngle);
        double arrowLen = s * 0.28;
        
        painter.setBrush(color);
        painter.setPen(Qt::NoPen);
        QPainterPath arrow;
        arrow.moveTo(ax, ay);
        arrow.lineTo(ax + arrowLen * 0.6, ay + arrowLen * 0.9);
        arrow.lineTo(ax - arrowLen * 0.55, ay + arrowLen * 0.2);
        arrow.closeSubpath();
        painter.drawPath(arrow);
        painter.end();
        
        return QIcon(pixmap);
    }

      
    static QIcon createRefreshIcon(int size = 16, const QColor& color = QColor(200, 200, 200))
    {
        const int scale = 4;
        const int hSize = size * scale;

        QPixmap pixmap(hSize, hSize);
        pixmap.setDevicePixelRatio(scale);
        pixmap.fill(Qt::transparent);

        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);

        double s = static_cast<double>(size);
        double cx = s / 2.0;
        double cy = s / 2.0;
        double r = s * 0.38;   
        double lw = s * 0.10;  

        QRectF arcRect(cx - r, cy - r, r * 2, r * 2);

        QPen pen(color);
        pen.setWidthF(lw);
        pen.setCapStyle(Qt::FlatCap);
        painter.setPen(pen);
        painter.setBrush(Qt::NoBrush);

        
        painter.drawArc(arcRect, 120 * 16, -300 * 16);

        
        
        double arrowQtDeg = 120.0;
        double arrowRad = arrowQtDeg * M_PI / 180.0;

        
        double arcX = cx + r * cos(arrowRad);
        double arcY = cy - r * sin(arrowRad);

        
        double tanQtDeg = 210.0;
        double tanRad = tanQtDeg * M_PI / 180.0;
        double dirX = cos(tanRad);       
        double dirY = -sin(tanRad);      

        
        double outX = cos(arrowRad);     
        double outY = -sin(arrowRad);    

        
        double tipLen = r * 0.6;
        double tipX = arcX + tipLen * dirX;
        double tipY = arcY + tipLen * dirY;

        
        double wingSpread = r * 0.5;
        
        double w1x = arcX + wingSpread * outX;
        double w1y = arcY + wingSpread * outY;
        
        double w2x = arcX - wingSpread * outX;
        double w2y = arcY - wingSpread * outY;

        painter.setPen(Qt::NoPen);
        painter.setBrush(color);
        QPainterPath arrow;
        arrow.moveTo(tipX, tipY);
        arrow.lineTo(w1x, w1y);
        arrow.lineTo(w2x, w2y);
        arrow.closeSubpath();
        painter.drawPath(arrow);

        painter.end();
        return QIcon(pixmap);
    }

      
    static QIcon createLineChartIcon(int size = 16, const QColor& color = QColor(200, 200, 200))
    {
        const int scale = 4;
        const int hSize = size * scale;

        QPixmap pixmap(hSize, hSize);
        pixmap.setDevicePixelRatio(scale);
        pixmap.fill(Qt::transparent);

        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);

        double s = static_cast<double>(size);

        double marginLeft = s * 0.08;
        double marginRight = s * 0.06;
        double marginBottom = s * 0.08;
        double axisLeft = marginLeft;
        double axisBottom = s - marginBottom;
        double axisRight = s - marginRight;

        
        double barAreaLeft = axisLeft + s * 0.14;
        double barAreaRight = axisRight - s * 0.04;
        double barAreaW = barAreaRight - barAreaLeft;
        double barW = barAreaW * 0.26;
        double gap = (barAreaW - barW * 3) / 2.0;
        double barBottom = axisBottom - s * 0.08; 
        double maxBarH = barBottom - s * 0.06; 

        
        double h1 = maxBarH * 0.90;
        double h2 = maxBarH * 0.40;
        double h3 = maxBarH * 0.70;

        
        double axisTop = barBottom - h1;

        
        QPen axisPen(color);
        axisPen.setWidthF(s * 0.07);
        axisPen.setCapStyle(Qt::RoundCap);
        painter.setPen(axisPen);
        painter.setBrush(Qt::NoBrush);
        painter.drawLine(QPointF(axisLeft, axisTop), QPointF(axisLeft, axisBottom));
        painter.drawLine(QPointF(axisLeft, axisBottom), QPointF(axisRight, axisBottom));

        
        QPen barPen(color);
        barPen.setWidthF(s * 0.06);
        barPen.setJoinStyle(Qt::MiterJoin);
        barPen.setCapStyle(Qt::SquareCap);
        painter.setPen(barPen);
        painter.setBrush(Qt::NoBrush);

        double x1 = barAreaLeft;
        double x2 = barAreaLeft + barW + gap;
        double x3 = barAreaLeft + 2 * (barW + gap);

        
        painter.drawRect(QRectF(x1, barBottom - h1, barW, h1));
        
        painter.drawRect(QRectF(x2, barBottom - h2, barW, h2));
        
        painter.drawRect(QRectF(x3, barBottom - h3, barW, h3));

        painter.end();
        return QIcon(pixmap);
    }

      
    static QIcon createBarChartIcon(int size = 16, const QColor& color = QColor(200, 200, 200))
    {
        const int scale = 4;
        const int hSize = size * scale;

        QPixmap pixmap(hSize, hSize);
        pixmap.setDevicePixelRatio(scale);
        pixmap.fill(Qt::transparent);

        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);

        double s = static_cast<double>(size);

        double marginLeft = s * 0.12;
        double marginRight = s * 0.10;
        double marginTop = s * 0.10;
        double marginBottom = s * 0.12;
        double axisLeft = marginLeft;
        double axisBottom = s - marginBottom;
        double axisTop = marginTop;
        double axisRight = s - marginRight;

        
        QPen axisPen(color);
        axisPen.setWidthF(s * 0.10);
        axisPen.setCapStyle(Qt::RoundCap);
        painter.setPen(axisPen);
        painter.setBrush(Qt::NoBrush);
        
        painter.drawLine(QPointF(axisLeft, axisTop), QPointF(axisLeft, axisBottom));
        
        painter.drawLine(QPointF(axisLeft, axisBottom), QPointF(axisRight, axisBottom));

        
        painter.setPen(Qt::NoPen);
        painter.setBrush(color);

        double barAreaLeft = axisLeft + s * 0.10;
        double barAreaRight = axisRight - s * 0.02;
        double barAreaHeight = axisBottom - axisTop - s * 0.08;
        double barWidth = (barAreaRight - barAreaLeft - s * 0.08) / 3.0;
        double gap = s * 0.04;

        
        double h1 = barAreaHeight * 0.4;
        painter.drawRoundedRect(QRectF(barAreaLeft, axisBottom - h1, barWidth, h1), 1.0, 1.0);

        
        double h2 = barAreaHeight * 0.85;
        painter.drawRoundedRect(QRectF(barAreaLeft + barWidth + gap, axisBottom - h2, barWidth, h2), 1.0, 1.0);

        
        double h3 = barAreaHeight * 0.6;
        painter.drawRoundedRect(QRectF(barAreaLeft + 2 * (barWidth + gap), axisBottom - h3, barWidth, h3), 1.0, 1.0);

        painter.end();
        return QIcon(pixmap);
    }

      
    static QPushButton* createWithText(QWidget* parent,
                                       const QIcon& icon,
                                       const QString& text,
                                       const QString& tooltip,
                                       int iconSize = 16)
    {
        QPushButton* btn = new QPushButton(text, parent);
        btn->setToolTip(tooltip);
        btn->setIcon(icon);
        btn->setIconSize(QSize(iconSize, iconSize));
        applyStyleWithText(btn);
        return btn;
    }
    
      
    static void applyStyle(QPushButton* btn)
    {
        btn->setStyleSheet(
            "QPushButton {"
            "  background-color: transparent;"
            "  border: none;"
            "  padding: 6px;"
            "}"
            "QPushButton:hover {"
            "  background-color: #2a2d2e;"
            "  border-radius: 4px;"
            "}"
            "QPushButton:pressed {"
            "  background-color: #6e4c9e;"
            "  border-radius: 4px;"
            "}"
            "QPushButton:disabled {"
            "  opacity: 0.3;"
            "}"
        );
    }
    
      
    static void applyStyleWithText(QPushButton* btn)
    {
        
        
        if (!btn->objectName().isEmpty()) {
            return;
        }
        
        
        btn->setStyleSheet(
            "QPushButton {"
            "  background-color: #3c3c3c;"
            "  border: 1px solid #555555;"
            "  border-radius: 4px;"
            "  padding: 6px 12px;"
            "  text-align: left;"
            "}"
            "QPushButton:hover {"
            "  background-color: #4a4a4a;"
            "  border: 1px solid #6e4c9e;"
            "}"
            "QPushButton:pressed {"
            "  background-color: #6e4c9e;"
            "  border: 1px solid #6e4c9e;"
            "}"
            "QPushButton:disabled {"
            "  opacity: 0.5;"
            "}"
        );
    }
    
      
    enum StandardIcon {
        Settings = QStyle::SP_FileDialogDetailedView,      
        Add = QStyle::SP_FileDialogNewFolder,              
        Remove = QStyle::SP_TrashIcon,                     
        Refresh = QStyle::SP_BrowserReload,                
        Save = QStyle::SP_DialogSaveButton,                
        Open = QStyle::SP_DirOpenIcon,                     
        Close = QStyle::SP_DirClosedIcon,                  
        Help = QStyle::SP_MessageBoxQuestion,              
        Info = QStyle::SP_MessageBoxInformation,           
        Warning = QStyle::SP_MessageBoxWarning,            
        Error = QStyle::SP_MessageBoxCritical,             
        Apply = QStyle::SP_DialogApplyButton,              
        Cancel = QStyle::SP_DialogCancelButton,            
        Ok = QStyle::SP_DialogOkButton,                    
        Up = QStyle::SP_ArrowUp,                           
        Down = QStyle::SP_ArrowDown,                       
        Left = QStyle::SP_ArrowLeft,                       
        Right = QStyle::SP_ArrowRight,                     
        Forward = QStyle::SP_ArrowForward,                 
        Back = QStyle::SP_ArrowBack                        
    };
};

#endif 

