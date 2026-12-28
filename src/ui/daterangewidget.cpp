/*
 * DataClonePro - Date Range Widget Implementation
 * Copyright (C) 2026
 */

#include "daterangewidget.h"

#include <QDateEdit>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QLabel>
#include <QCalendarWidget>
#include <QTextCharFormat>
#include <QToolButton>
#include <QComboBox>
#include <QSpinBox>
#include <QStandardItemModel>
#include <QMenu>
#include <QWindow>

DateRangeWidget::DateRangeWidget(QWidget* parent)
    : QWidget(parent)
{
    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(6);

    m_startEdit = new QDateEdit(this);
    m_startEdit->setCalendarPopup(true);
    m_startEdit->setDisplayFormat("yyyy-MM-dd");
    m_startEdit->setMinimumWidth(120);
    m_startEdit->setMinimumDate(QDate(1900, 1, 1));
    applyCalendarStyle(m_startEdit);
    layout->addWidget(m_startEdit, 1);

    m_separator = new QLabel("\u2014", this);
    m_separator->setAlignment(Qt::AlignCenter);
    m_separator->setFixedWidth(20);
    m_separator->setStyleSheet("color: #888888; font-size: 14px;");
    layout->addWidget(m_separator);

    m_endEdit = new QDateEdit(this);
    m_endEdit->setCalendarPopup(true);
    m_endEdit->setDisplayFormat("yyyy-MM-dd");
    m_endEdit->setMinimumWidth(120);
    m_endEdit->setMinimumDate(QDate(1900, 1, 1));
    applyCalendarStyle(m_endEdit);
    layout->addWidget(m_endEdit, 1);

    connect(m_startEdit, &QDateEdit::dateChanged, this, &DateRangeWidget::onStartDateChanged);
    connect(m_endEdit, &QDateEdit::dateChanged, this, &DateRangeWidget::onEndDateChanged);
}

QDate DateRangeWidget::startDate() const { return m_startEdit->date(); }
QDate DateRangeWidget::endDate() const { return m_endEdit->date(); }

void DateRangeWidget::setStartDate(const QDate& date)
{
    m_updating = true;
    m_startEdit->setDate(date);
    
    
    if (m_endEdit->date() < m_startEdit->date())
        m_endEdit->setDate(m_startEdit->date());
    
    if (m_maxDaysRange > 0 && m_startEdit->date().daysTo(m_endEdit->date()) > m_maxDaysRange)
        m_endEdit->setDate(m_startEdit->date().addDays(m_maxDaysRange));
    m_updating = false;
}

void DateRangeWidget::setEndDate(const QDate& date)
{
    m_updating = true;
    m_endEdit->setDate(date);
    
    
    if (m_startEdit->date() > m_endEdit->date())
        m_startEdit->setDate(m_endEdit->date());
    
    if (m_maxDaysRange > 0 && m_startEdit->date().daysTo(m_endEdit->date()) > m_maxDaysRange)
        m_startEdit->setDate(m_endEdit->date().addDays(-m_maxDaysRange));
    m_updating = false;
}

void DateRangeWidget::setDateRange(const QDate& start, const QDate& end)
{
    m_updating = true;
    
    if (start > end) {
        m_startEdit->setDate(end);
        m_endEdit->setDate(start);
    } else {
        m_startEdit->setDate(start);
        m_endEdit->setDate(end);
    }
    if (m_maxDaysRange > 0) {
        const QDate minStart = m_endEdit->date().addDays(-m_maxDaysRange);
        if (m_startEdit->date() < minStart)
            m_startEdit->setDate(minStart);
    }
    resetEditConstraints();
    m_updating = false;
    emit dateRangeChanged(m_startEdit->date(), m_endEdit->date());
}

void DateRangeWidget::setMinimumStartDate(const QDate& date)
{
    m_globalMinDate = date;
    
    resetEditConstraints();
}

void DateRangeWidget::setMaximumEndDate(const QDate& date)
{
    m_globalMaxDate = date;
    
    
    resetEditConstraints();
}

void DateRangeWidget::setMaxDaysRange(int days)
{
    m_maxDaysRange = days;
    
    if (m_maxDaysRange > 0 && m_startEdit->date().daysTo(m_endEdit->date()) > m_maxDaysRange) {
        m_updating = true;
        m_startEdit->setDate(m_endEdit->date().addDays(-m_maxDaysRange));
        m_updating = false;
        emit dateRangeChanged(m_startEdit->date(), m_endEdit->date());
    }
}

void DateRangeWidget::setDisplayFormat(const QString& format)
{
    m_startEdit->setDisplayFormat(format);
    m_endEdit->setDisplayFormat(format);
}

void DateRangeWidget::setLocale(const QLocale& locale)
{
    m_startEdit->setLocale(locale);
    m_endEdit->setLocale(locale);
}

void DateRangeWidget::resetEditConstraints()
{
    const QDate minDate = m_globalMinDate.isValid() ? m_globalMinDate : QDate(1900, 1, 1);
    m_startEdit->setMinimumDate(minDate);
    m_endEdit->setMinimumDate(minDate);
    if (m_globalMaxDate.isValid()) {
        m_startEdit->setMaximumDate(m_globalMaxDate);
        m_endEdit->setMaximumDate(m_globalMaxDate);
    }
    else {
        
        m_startEdit->setMaximumDate(QDate(9999, 12, 31));
        m_endEdit->setMaximumDate(QDate(9999, 12, 31));
    }
    
    for (const auto& sync : m_calendarNavSyncers) {
        sync();
    }
}

void DateRangeWidget::onStartDateChanged(const QDate& date)
{
    if (m_updating) return;
    m_updating = true;

    if (m_maxDaysRange > 0) {
        QDate maxEnd = date.addDays(m_maxDaysRange);
        if (m_globalMaxDate.isValid() && maxEnd > m_globalMaxDate)
            maxEnd = m_globalMaxDate;
        if (m_endEdit->date() > maxEnd)
            m_endEdit->setDate(maxEnd);
        if (m_endEdit->date() < date)
            m_endEdit->setDate(date);
    } else {
        if (m_endEdit->date() < date)
            m_endEdit->setDate(date);
    }

    resetEditConstraints();
    m_updating = false;
    emit dateRangeChanged(m_startEdit->date(), m_endEdit->date());

    if (auto* cal = m_endEdit->calendarWidget())
        updateDisabledDateFormats(cal, m_endEdit->minimumDate(), m_endEdit->maximumDate());
    if (auto* cal = m_startEdit->calendarWidget())
        updateDisabledDateFormats(cal, m_startEdit->minimumDate(), m_startEdit->maximumDate());
}

void DateRangeWidget::onEndDateChanged(const QDate& date)
{
    if (m_updating) return;
    m_updating = true;

    if (m_maxDaysRange > 0) {
        QDate minStart = date.addDays(-m_maxDaysRange);
        if (m_startEdit->date() < minStart)
            m_startEdit->setDate(minStart);
        if (m_startEdit->date() > date)
            m_startEdit->setDate(date);
    } else {
        if (m_startEdit->date() > date)
            m_startEdit->setDate(date);
    }

    resetEditConstraints();
    m_updating = false;
    emit dateRangeChanged(m_startEdit->date(), m_endEdit->date());

    if (auto* cal = m_startEdit->calendarWidget())
        updateDisabledDateFormats(cal, m_startEdit->minimumDate(), m_startEdit->maximumDate());
    if (auto* cal = m_endEdit->calendarWidget())
        updateDisabledDateFormats(cal, m_endEdit->minimumDate(), m_endEdit->maximumDate());
}

void DateRangeWidget::updateMonthComboForYear(QComboBox* monthCombo, QCalendarWidget* cal, int year)
{
    if (!monthCombo || !cal) return;

    QDate today = QDate::currentDate();
    int currentMonth = monthCombo->currentData().toInt();

    monthCombo->blockSignals(true);
    monthCombo->clear();

    for (int m = 1; m <= 12; ++m) {
        QString label = QString("%1").arg(m, 2, 10, QChar('0'));
        monthCombo->addItem(label, m);

        
        if (m_globalMaxDate.isValid()) {
            if (year > m_globalMaxDate.year() ||
                (year == m_globalMaxDate.year() && m > m_globalMaxDate.month())) {
                
                int idx = monthCombo->count() - 1;
                auto* model = qobject_cast<QStandardItemModel*>(monthCombo->model());
                if (model) {
                    model->item(idx)->setEnabled(false);
                }
            }
        } else if (year > today.year() || (year == today.year() && m > today.month())) {
            int idx = monthCombo->count() - 1;
            auto* model = qobject_cast<QStandardItemModel*>(monthCombo->model());
            if (model) {
                model->item(idx)->setEnabled(false);
            }
        }
    }

    
    int restoreIdx = monthCombo->findData(currentMonth);
    if (restoreIdx >= 0) {
        monthCombo->setCurrentIndex(restoreIdx);
    } else {
        monthCombo->setCurrentIndex(0);
    }
    monthCombo->blockSignals(false);
}

static bool isMonthEnabled(int month, int year, const QDate& globalMaxDate)
{
    
    
    if (globalMaxDate.isValid()) {
        if (year > globalMaxDate.year() ||
            (year == globalMaxDate.year() && month > globalMaxDate.month())) {
            return false;
        }
    }
    return true;
}

void DateRangeWidget::customizeCalendarNavigation(QCalendarWidget* cal)
{
    if (!cal) return;

    
    
    
    auto oldMonthBtn = cal->findChild<QToolButton*>("qt_calendar_monthbutton");
    auto oldYearBtn = cal->findChild<QToolButton*>("qt_calendar_yearbutton");
    auto oldYearEdit = cal->findChild<QSpinBox*>("qt_calendar_yearedit");

    if (oldMonthBtn) oldMonthBtn->hide();
    if (oldYearBtn) oldYearBtn->hide();
    if (oldYearEdit) oldYearEdit->hide();

    
    auto* navBar = cal->findChild<QWidget*>("qt_calendar_navigationbar");
    if (!navBar) return;

    
    auto* prevBtn = cal->findChild<QToolButton*>("qt_calendar_prevmonth");
    auto* nextBtn = cal->findChild<QToolButton*>("qt_calendar_nextmonth");

    
    if (prevBtn) prevBtn->hide();
    if (nextBtn) nextBtn->hide();

    
    auto* yearPrevBtn = new QToolButton(navBar);
    yearPrevBtn->setObjectName("custom_year_prev");
    yearPrevBtn->setText(QString::fromUtf8("\xe2\x97\x80"));  
    yearPrevBtn->setFixedSize(24, 24);
    yearPrevBtn->setCursor(Qt::PointingHandCursor);
    yearPrevBtn->setStyleSheet(
        "QToolButton { color: #e0e0e0; background-color: transparent; border: none;"
        " font-size: 10pt; padding: 2px; }"
        "QToolButton:hover { background-color: #3c3c3c; }"
        "QToolButton:disabled { color: #505050; }"
    );

    
    auto* yearSpin = new QSpinBox(navBar);
    yearSpin->setObjectName("custom_year_spin");
    yearSpin->setRange(1900, 2100);
    yearSpin->setValue(cal->yearShown());
    yearSpin->setButtonSymbols(QAbstractSpinBox::NoButtons);
    yearSpin->setFixedWidth(52);
    yearSpin->setAlignment(Qt::AlignCenter);
    yearSpin->setStyleSheet(
        "QSpinBox { background-color: #2d2d2d; color: #cccccc; border: 1px solid #3c3c3c;"
        " padding: 2px 4px; font-size: 9pt; }"
    );

    
    auto* yearNextBtn = new QToolButton(navBar);
    yearNextBtn->setObjectName("custom_year_next");
    yearNextBtn->setText(QString::fromUtf8("\xe2\x96\xb6"));  
    yearNextBtn->setFixedSize(24, 24);
    yearNextBtn->setCursor(Qt::PointingHandCursor);
    yearNextBtn->setStyleSheet(
        "QToolButton { color: #e0e0e0; background-color: transparent; border: none;"
        " font-size: 10pt; padding: 2px; }"
        "QToolButton:hover { background-color: #3c3c3c; }"
        "QToolButton:disabled { color: #505050; }"
    );

    
    auto* monthBtn = new QToolButton(navBar);
    monthBtn->setObjectName("custom_month_btn");
    monthBtn->setFixedSize(44, 24);
    monthBtn->setPopupMode(QToolButton::InstantPopup);
    monthBtn->setCursor(Qt::PointingHandCursor);
    monthBtn->setStyleSheet(
        "QToolButton { background-color: #2d2d2d; color: #cccccc; border: 1px solid #3c3c3c;"
        " padding: 2px 4px; font-size: 9pt; }"
        "QToolButton:hover { background-color: #3c3c3c; }"
        "QToolButton::menu-indicator { image: none; width: 0; height: 0; }"
    );

    QMenu* monthMenu = new QMenu(monthBtn);
    monthMenu->setStyleSheet(
        "QMenu { background-color: #2d2d2d; color: #cccccc; border: 1px solid #3c3c3c; }"
        "QMenu::item { padding: 4px 16px; }"
        "QMenu::item:selected { background-color: #6e4c9e; }"
        "QMenu::item:disabled { color: #505050; }"
        "QScrollBar:vertical { background-color: #2d2d2d; width: 4px; border: none; }"
        "QScrollBar::handle:vertical { background-color: #555555; min-height: 16px; border-radius: 2px; }"
        "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0px; }"
    );

#ifdef Q_OS_MAC
    monthBtn->setPopupMode(QToolButton::DelayedPopup);
    connect(monthBtn, &QToolButton::clicked, monthBtn, [monthBtn, monthMenu]() {
        QPoint pos = monthBtn->mapToGlobal(QPoint(0, monthBtn->height()));
        monthMenu->popup(pos);
        if (monthMenu->windowHandle()) {
            monthMenu->windowHandle()->raise();
        }
    });
#endif

    
    int shownYear = cal->yearShown();
    for (int m = 1; m <= 12; ++m) {
        QString label = QString("%1").arg(m, 2, 10, QChar('0'));
        QAction* action = monthMenu->addAction(label);
        action->setData(m);
        action->setEnabled(isMonthEnabled(m, shownYear, m_globalMaxDate));
    }
    monthBtn->setMenu(monthMenu);
    monthBtn->setText(QString("%1").arg(cal->monthShown(), 2, 10, QChar('0')));

    
    
    if (auto* oldLayout = navBar->layout()) {
        QLayoutItem* item;
        while ((item = oldLayout->takeAt(0)) != nullptr) {
            if (item->widget()) {
                item->widget()->setParent(navBar);
            }
            delete item;
        }
        delete oldLayout;
    }

    auto* navLayout = new QHBoxLayout(navBar);
    navLayout->setContentsMargins(4, 2, 4, 2);
    navLayout->setSpacing(2);

    navLayout->addStretch();
    navLayout->addWidget(yearPrevBtn);
    navLayout->addWidget(yearSpin);
    navLayout->addWidget(yearNextBtn);
    navLayout->addWidget(monthBtn);
    navLayout->addStretch();

    
    
    
    const auto syncNavigationControls = [this, cal, yearSpin, monthBtn, monthMenu, yearPrevBtn, yearNextBtn]() {
        const QDate minDate = cal->minimumDate();
        const QDate maxDate = cal->maximumDate();
        const QDate pageStart(cal->yearShown(), cal->monthShown(), 1);
        if (maxDate.isValid() && pageStart > maxDate) {
            cal->setCurrentPage(maxDate.year(), maxDate.month());  
            return;
        }
        if (minDate.isValid() && pageStart.addMonths(1) <= minDate) {
            cal->setCurrentPage(minDate.year(), minDate.month());
            return;
        }
        const int year = cal->yearShown();
        const int month = cal->monthShown();
        yearSpin->blockSignals(true);
        yearSpin->setValue(year);
        yearSpin->blockSignals(false);
        monthBtn->setText(QString("%1").arg(month, 2, 10, QChar('0')));
        for (QAction* action : monthMenu->actions()) {
            action->setEnabled(isMonthEnabled(action->data().toInt(), year, m_globalMaxDate));
        }
        
        yearPrevBtn->setEnabled(QDate(year - 1, month, 1).addMonths(1) > minDate);
        yearNextBtn->setEnabled(QDate(year + 1, month, 1) <= maxDate);
        updateDisabledDateFormats(cal, minDate, maxDate);
    };
    
    m_calendarNavSyncers.append(syncNavigationControls);

    
    connect(yearPrevBtn, &QToolButton::clicked, cal,
        [yearSpin, syncNavigationControls]() {
            int year = yearSpin->value() - 1;
            if (year < 1900) return;
            yearSpin->setValue(year);
            syncNavigationControls();
        });

    
    connect(yearNextBtn, &QToolButton::clicked, cal,
        [yearSpin, syncNavigationControls]() {
            int year = yearSpin->value() + 1;
            if (year > 2100) return;
            yearSpin->setValue(year);
            syncNavigationControls();
        });

    
    connect(yearSpin, QOverload<int>::of(&QSpinBox::valueChanged), cal,
        [cal, monthBtn, yearSpin, syncNavigationControls](int year) {
            int month = monthBtn->text().toInt();
            if (month < 1) month = 1;
            cal->setCurrentPage(year, month);
            syncNavigationControls();
        });

    
    connect(monthMenu, &QMenu::triggered, cal,
        [cal, monthBtn, yearSpin, syncNavigationControls](QAction* action) {
            int month = action->data().toInt();
            if (month < 1) return;
            monthBtn->setText(QString("%1").arg(month, 2, 10, QChar('0')));
            cal->setCurrentPage(yearSpin->value(), month);
            syncNavigationControls();
        });

    
    connect(cal, &QCalendarWidget::currentPageChanged, cal,
        [syncNavigationControls](int, int) {
            syncNavigationControls();
        });

    
    syncNavigationControls();
}

void DateRangeWidget::applyCalendarStyle(QDateEdit* dateEdit)
{
    dateEdit->setStyleSheet(R"(
        QDateEdit {
            background-color: #2d2d2d;
            color: #cccccc;
            border: 1px solid #3c3c3c;
            padding: 4px;
        }
        QDateEdit::drop-down {
            subcontrol-origin: padding;
            subcontrol-position: top right;
            width: 20px;
            border-left: 1px solid #3c3c3c;
            background-color: #2d2d2d;
        }
        QDateEdit::down-arrow {
            image: url(:/icons/arrow-down.png);
            width: 12px;
            height: 12px;
        }
    )");

    if (auto* cal = dateEdit->calendarWidget()) {
        
        cal->setFirstDayOfWeek(Qt::Monday);
        
        cal->setVerticalHeaderFormat(QCalendarWidget::NoVerticalHeader);

        cal->setStyleSheet(
            
            "QCalendarWidget { background-color: #2d2d2d; }"
            
            "QCalendarWidget QWidget#qt_calendar_navigationbar { background-color: #252526; padding: 2px; }"
            
            "QCalendarWidget QToolButton { color: #e0e0e0; background-color: transparent; border: none;"
            " padding: 4px 6px; font-size: 9pt; }"
            "QCalendarWidget QToolButton:hover { background-color: #3c3c3c; }"
            "QCalendarWidget QToolButton:disabled { color: #505050; }"
            
            "QCalendarWidget QAbstractItemView {"
            " background-color: #2d2d2d; color: #cccccc;"
            " selection-background-color: #6e4c9e; selection-color: #ffffff;"
            " outline: none; }"
            "QCalendarWidget QAbstractItemView::item:hover { background-color: #8b6bb7; color: #ffffff; }"
            "QCalendarWidget QAbstractItemView:disabled { color: #4a4a4a; }"
            
            "QCalendarWidget QHeaderView::section {"
            " background-color: #252526; color: #888888; border: none;"
            " font-size: 8pt; padding: 2px; }"
        );

        
        QTextCharFormat weekdayFmt;
        weekdayFmt.setForeground(QColor(0xcc, 0xcc, 0xcc));
        cal->setWeekdayTextFormat(Qt::Saturday, weekdayFmt);
        cal->setWeekdayTextFormat(Qt::Sunday, weekdayFmt);

        
        customizeCalendarNavigation(cal);
    }

    connect(dateEdit, &QDateEdit::dateChanged, this, [this, dateEdit]() {
        if (auto* cal = dateEdit->calendarWidget()) {
            updateDisabledDateFormats(cal, dateEdit->minimumDate(), dateEdit->maximumDate());
        }
    });
}

void DateRangeWidget::updateDisabledDateFormats(QCalendarWidget* cal, const QDate& minDate, const QDate& maxDate)
{
    if (!cal) return;

    QTextCharFormat disabledFmt;
    disabledFmt.setForeground(QColor(0x50, 0x50, 0x50));
    disabledFmt.setFontStrikeOut(true);

    QTextCharFormat normalFmt;
    normalFmt.setForeground(QColor(0xcc, 0xcc, 0xcc));

    QDate monthStart(cal->yearShown(), cal->monthShown(), 1);
    QDate monthEnd = monthStart.addMonths(1).addDays(-1);

    int startDayOfWeek = monthStart.dayOfWeek();
    QDate prevVisibleStart = monthStart.addDays(-(startDayOfWeek - 1));
    QDate nextVisibleEnd = monthEnd.addDays(6 - (monthEnd.dayOfWeek() % 7));

    for (QDate d = prevVisibleStart; d <= nextVisibleEnd; d = d.addDays(1)) {
        bool isDisabled = (minDate.isValid() && d < minDate) || (maxDate.isValid() && d > maxDate);
        if (isDisabled) {
            cal->setDateTextFormat(d, disabledFmt);
        } else {
            cal->setDateTextFormat(d, normalFmt);
        }
    }
}
