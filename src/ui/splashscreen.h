/*
 * DataClonePro - Splash Screen
 * Custom splash screen with adjustable message position
 * Copyright (C) 2026
 */

#ifndef SPLASHSCREEN_H
#define SPLASHSCREEN_H

#include <QSplashScreen>
#include <QPixmap>
#include <QPainter>


class CustomSplashScreen : public QSplashScreen
{
public:
	CustomSplashScreen(const QPixmap& pixmap);

	void setMessageOffset(int offset);

	
	QString currentMessage() const { return m_message; }

	void showMessage(const QString& message, int alignment = Qt::AlignLeft, const QColor& color = Qt::black);

protected:
	void drawContents(QPainter* painter) override;

private:
	QString m_message;
	int m_alignment = Qt::AlignLeft;
	QColor m_color = Qt::black;
	int m_messageOffset = 40;  
};


QPixmap createSplashPixmap();


namespace SplashConstants {
    constexpr int FADE_STEP = 51;               
    constexpr int FADE_DELAY_MS = 10;            
    constexpr int RENDER_WAIT_ITERATIONS = 20;   
    constexpr int RENDER_WAIT_MS = 10;           
}

#endif 
