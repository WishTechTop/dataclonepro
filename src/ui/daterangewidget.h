/*
 * DataClonePro - Date Range Widget
 * A compact date range picker with built-in start ≤ end constraint
 * Copyright (C) 2026
 */

#ifndef DATERANGEWIDGET_H
#define DATERANGEWIDGET_H

#include <QWidget>
#include <QDate>
#include <QList>
#include <functional>

class QDateEdit;
class QLabel;
class QCalendarWidget;
class QToolButton;
class QComboBox;

  
class DateRangeWidget : public QWidget
{
    Q_OBJECT

public:
    explicit DateRangeWidget(QWidget* parent = nullptr);

    QDate startDate() const;
    QDate endDate() const;
    void setStartDate(const QDate& date);
    void setEndDate(const QDate& date);
    void setDateRange(const QDate& start, const QDate& end);
    void setMinimumStartDate(const QDate& date);
    void setMaximumEndDate(const QDate& date);
    void setMaxDaysRange(int days);
    void setDisplayFormat(const QString& format);
    void setLocale(const QLocale& locale);

signals:
    void dateRangeChanged(const QDate& start, const QDate& end);

private:
    void onStartDateChanged(const QDate& date);
    void onEndDateChanged(const QDate& date);
    void resetEditConstraints();
    void applyCalendarStyle(QDateEdit* dateEdit);
    void customizeCalendarNavigation(QCalendarWidget* cal);
    void updateMonthComboForYear(QComboBox* monthCombo, QCalendarWidget* cal, int year);
    void updateDisabledDateFormats(QCalendarWidget* cal, const QDate& minDate, const QDate& maxDate);

    QDateEdit* m_startEdit;
    QDateEdit* m_endEdit;
    QLabel* m_separator;
    int m_maxDaysRange = 0;
    bool m_updating = false;
    QDate m_globalMinDate;
    QDate m_globalMaxDate;
    
    QList<std::function<void()>> m_calendarNavSyncers;
};

#endif 
