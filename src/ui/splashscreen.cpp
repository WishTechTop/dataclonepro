/*
 * DataClonePro - Splash Screen Implementation
 * Custom splash screen with adjustable message position
 * Copyright (C) 2026
 */

#include "splashscreen.h"

#include <QApplication>
#include <QCoreApplication>
#include <QLinearGradient>
#include <QRadialGradient>
#include <QFont>
#include <QSvgRenderer>
#include <QIcon>



CustomSplashScreen::CustomSplashScreen(const QPixmap& pixmap)
	: QSplashScreen(pixmap), m_messageOffset(40)
{
}

void CustomSplashScreen::setMessageOffset(int offset)
{
	m_messageOffset = offset;
}

void CustomSplashScreen::showMessage(const QString& message, int alignment, const QColor& color)
{
	m_message = message;
	m_alignment = alignment;
	m_color = color;
	
	update();
}

void CustomSplashScreen::drawContents(QPainter* painter)
{
	if (m_message.isEmpty()) return;

	QRect rect = this->rect();
	
	rect.setBottom(rect.bottom() - m_messageOffset);

	painter->setPen(m_color);
	
#ifdef Q_OS_MAC
	QFont font("Helvetica Neue", 9);
#else
	QFont font("Segoe UI", 9);
#endif
	painter->setFont(font);
	
	painter->drawText(rect, m_alignment | Qt::TextWordWrap, m_message);
}



QPixmap createSplashPixmap()
{
	
	qreal dpr = qApp ? qApp->devicePixelRatio() : 1.0;
	if (dpr < 1.0) dpr = 1.0;

	int logW = 400, logH = 300;
	int pixW = qRound(logW * dpr), pixH = qRound(logH * dpr);

	QPixmap pixmap(pixW, pixH);
	pixmap.setDevicePixelRatio(dpr);
	pixmap.fill(QColor("#1e1e1e"));

	
	QPainter painter(&pixmap);
	painter.setRenderHint(QPainter::Antialiasing);
	painter.setRenderHint(QPainter::TextAntialiasing);

	
	QRect logRect(0, 0, logW, logH);
	QLinearGradient gradient(0, 0, logW, logH);
	gradient.setColorAt(0, QColor("#252526"));
	gradient.setColorAt(1, QColor("#1e1e1e"));
	painter.fillRect(logRect, gradient);

	
	int contentOffset = -20;  

	
	{
		QSvgRenderer svgRenderer(QString(":/icons/app_icon.svg"));
		if (svgRenderer.isValid()) {
			
			int iconW = 125;
			int iconH = 80;
			int iconX = (logW - iconW) / 2;
			int iconY = 50 + contentOffset;
			svgRenderer.render(&painter, QRectF(iconX, iconY, iconW, iconH));
		}
	}

	
#ifdef Q_OS_MAC
	QFont titleFont("Helvetica Neue", 24, QFont::Bold);
#else
	QFont titleFont("Segoe UI", 24, QFont::Bold);
#endif
	painter.setFont(titleFont);
	painter.setPen(QColor("#ffffff"));
	painter.drawText(logRect.adjusted(0, 130 + contentOffset, 0, 0), Qt::AlignHCenter | Qt::AlignTop, "DataClonePro");

	
#ifdef Q_OS_MAC
	QFont subtitleFont("Helvetica Neue", 12);
#else
	QFont subtitleFont("Segoe UI", 12);
#endif
	painter.setFont(subtitleFont);
	painter.setPen(QColor("#808080"));
	QString subtitle = QCoreApplication::translate("SplashScreen", "Data Clone Tool");
	painter.drawText(logRect.adjusted(0, 180 + contentOffset, 0, 0), Qt::AlignHCenter | Qt::AlignTop, subtitle);

	
#ifdef Q_OS_MAC
	QFont loadingFont("Helvetica Neue", 9);
#else
	QFont loadingFont("Segoe UI", 9);
#endif
	painter.setFont(loadingFont);
	painter.setPen(QColor("#7c4dff"));
	QString loading = QCoreApplication::translate("SplashScreen", "Loading...");
	painter.drawText(logRect.adjusted(0, 0, 0, -70), Qt::AlignHCenter | Qt::AlignBottom, loading);

	
	painter.setPen(QColor("#606060"));
	painter.drawText(logRect.adjusted(0, 0, -10, -10), Qt::AlignRight | Qt::AlignBottom, "v1.0.0");

	
	painter.setPen(QPen(QColor("#3c3c3c"), 1));
	painter.setBrush(Qt::NoBrush);
	painter.drawRect(0, 0, logW - 1, logH - 1);

	painter.end();
	return pixmap;
}