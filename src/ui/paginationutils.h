#ifndef PAGINATIONUTILS_H
#define PAGINATIONUTILS_H

#include <QWidget>
#include <QLineEdit>
#include <QLabel>
#include <QHBoxLayout>
#include <QIntValidator>
#include <QFontMetrics>
#include <QEvent>
#include <QKeyEvent>
#include <functional>

  
class PageJumpEdit : public QWidget
{
    Q_OBJECT

public:
    using JumpCallback = std::function<void(int page)>;

    explicit PageJumpEdit(QWidget* parent = nullptr)
        : QWidget(parent)
        , m_currentPage(1)
        , m_totalPages(1)
    {
        QHBoxLayout* layout = new QHBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(1);

        m_edit = new QLineEdit(this);
        m_edit->setAlignment(Qt::AlignRight);
        m_edit->setFixedHeight(20);
        m_edit->setText("1");
        
        m_edit->setFocusPolicy(Qt::ClickFocus);
        m_edit->setStyleSheet(
            "QLineEdit {"
            "  background-color: #2d2d2d;"
            "  color: #cccccc;"
            "  border: 1px solid #3c3c3c;"
            "  border-radius: 2px;"
            "  font-weight: bold;"
            "  padding: 0px 2px;"
            "}"
            "QLineEdit:focus {"
            "  border: 1px solid #7c4dff;"
            "}"
        );
        QFont initialEditFont = m_edit->font();
        initialEditFont.setPixelSize(12);
        m_edit->setFont(initialEditFont);

        
        QFontMetrics editFm(m_edit->font());
        int defaultEditWidth = editFm.horizontalAdvance("99999") + 12;
        m_edit->setFixedWidth(defaultEditWidth);

        m_suffixLabel = new QLabel(this);
        m_suffixLabel->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        m_suffixLabel->setStyleSheet(
            "color: #cccccc; font-weight: bold; "
            "background: transparent; border: none;"
        );
        QFont initialSuffixFont = m_suffixLabel->font();
        initialSuffixFont.setPixelSize(12);
        m_suffixLabel->setFont(initialSuffixFont);
        m_suffixLabel->setText("/ 1");

        
        QFontMetrics suffixFm(m_suffixLabel->font());
        int suffixMinWidth = suffixFm.horizontalAdvance("/ 99999") + 4;
        m_suffixLabel->setMinimumWidth(suffixMinWidth);

        layout->addStretch();
        layout->addWidget(m_edit);
        layout->addWidget(m_suffixLabel);
        layout->addStretch();

        m_defaultFontSize = m_edit->font().pixelSize() > 0 ? m_edit->font().pixelSize() : 12;
        setFixedWidth(defaultEditWidth + suffixMinWidth + 10);

        
        m_edit->installEventFilter(this);
    }

    void setPageInfo(int currentPage, int totalPages)
    {
        m_currentPage = currentPage;
        m_totalPages = totalPages;
        m_edit->blockSignals(true);
        m_edit->setText(QString::number(currentPage));
        m_edit->blockSignals(false);
        m_suffixLabel->setText(QString("/ %1").arg(totalPages));

        int pageDigits = QString::number(currentPage).length();
        int totalDigits = QString::number(totalPages).length();
        int maxDigits = qMax(pageDigits, totalDigits);

        if (maxDigits > 5) {
            
            int fontSize = m_defaultFontSize;
            QFont editFont = m_edit->font();
            QFont suffixFont = m_suffixLabel->font();
            for (int sz = m_defaultFontSize - 1; sz >= 7; --sz) {
                editFont.setPixelSize(sz);
                QFontMetrics fm(editFont);
                int needed = fm.horizontalAdvance(QString(maxDigits, '9')) + 12;
                
                QFont baseFont = m_edit->font();
                baseFont.setPixelSize(m_defaultFontSize);
                QFontMetrics baseFm(baseFont);
                int baseWidth = baseFm.horizontalAdvance("99999") + 12;
                if (needed <= baseWidth) {
                    fontSize = sz;
                    break;
                }
                fontSize = sz;
            }
            editFont.setPixelSize(fontSize);
            suffixFont.setPixelSize(fontSize);
            m_edit->setFont(editFont);
            m_suffixLabel->setFont(suffixFont);
        } else {
            
            QFont editFont = m_edit->font();
            QFont suffixFont = m_suffixLabel->font();
            editFont.setPixelSize(m_defaultFontSize);
            suffixFont.setPixelSize(m_defaultFontSize);
            m_edit->setFont(editFont);
            m_suffixLabel->setFont(suffixFont);
        }

        
        int digits = qMax(5, maxDigits);
        QFont layoutEditFont = m_edit->font();
        layoutEditFont.setPixelSize(m_defaultFontSize);
        QFontMetrics editFm(layoutEditFont);
        int editWidth = editFm.horizontalAdvance(QString(digits, '9')) + 12;
        m_edit->setFixedWidth(editWidth);

        QFont layoutSuffixFont = m_suffixLabel->font();
        layoutSuffixFont.setPixelSize(m_defaultFontSize);
        QFontMetrics suffixFm(layoutSuffixFont);
        int suffixWidth = suffixFm.horizontalAdvance(QString("/ ") + QString(digits, '9')) + 4;
        m_suffixLabel->setMinimumWidth(suffixWidth);

        setFixedWidth(editWidth + suffixWidth + 10);
    }

    void setJumpCallback(const JumpCallback& callback)
    {
        m_jumpCallback = callback;
    }

protected:
    bool eventFilter(QObject* obj, QEvent* event) override
    {
        if (obj == m_edit) {
            if (event->type() == QEvent::KeyPress) {
                QKeyEvent* ke = static_cast<QKeyEvent*>(event);
                if (ke->key() == Qt::Key_Return || ke->key() == Qt::Key_Enter) {
                    onEditingFinished();
                    return true;  
                }
            } else if (event->type() == QEvent::FocusOut) {
                onFocusLost();
                return true;  
            }
        }
        return QWidget::eventFilter(obj, event);
    }

private slots:
    void onEditingFinished()
    {
        QString text = m_edit->text().trimmed();
        bool ok = false;
        int page = text.toInt(&ok);

        if (ok && page >= 1 && page <= m_totalPages) {
            if (page != m_currentPage && m_jumpCallback) {
                m_jumpCallback(page);
            }
        } else {
            
            m_edit->blockSignals(true);
            m_edit->setText(QString::number(m_currentPage));
            m_edit->blockSignals(false);
        }
        
        m_edit->clearFocus();
    }

    void onFocusLost()
    {
        
        m_edit->blockSignals(true);
        m_edit->setText(QString::number(m_currentPage));
        m_edit->blockSignals(false);
    }

private:
    QLineEdit* m_edit;
    QLabel* m_suffixLabel;
    int m_currentPage;
    int m_totalPages;
    int m_defaultFontSize;
    JumpCallback m_jumpCallback;
};


static inline void setPageNumLabelText(QLabel* label, const QString& text, int fixedWidth = 90, int defaultFontSize = 12)
{
    label->setText(text);
    QFont font = label->font();
    font.setPixelSize(defaultFontSize);
    font.setBold(true);
    QFontMetrics fm(font);
    int textWidth = fm.horizontalAdvance(text);
    if (textWidth > fixedWidth - 4) {
        int fontSize = defaultFontSize;
        while (fontSize > 8 && textWidth > fixedWidth - 4) {
            fontSize--;
            font.setPixelSize(fontSize);
            fm = QFontMetrics(font);
            textWidth = fm.horizontalAdvance(text);
        }
    }
    label->setFont(font);
}

#include <QPushButton>
#include <QPainter>
#include <QApplication>

  
class SplitIconButton : public QPushButton
{
    Q_OBJECT
public:
    SplitIconButton(bool isFirst, QWidget* parent = nullptr)
        : QPushButton(parent), m_isFirst(isFirst)
    {
        setText(QString());
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, false);

        QColor bg, fg;
        if (!isEnabled()) {
            bg = QColor(0x2a, 0x2a, 0x2a);
            fg = QColor(0x55, 0x55, 0x55);
        } else if (underMouse() && QApplication::mouseButtons() & Qt::LeftButton) {
            bg = QColor(0x5a, 0x3d, 0x8a);
            fg = QColor(0xff, 0xff, 0xff);
        } else if (underMouse()) {
            bg = QColor(0x6e, 0x4c, 0x9e);
            fg = QColor(0xff, 0xff, 0xff);
        } else {
            bg = QColor(0x3c, 0x3c, 0x3c);
            fg = QColor(0xcc, 0xcc, 0xcc);
        }

        p.setPen(Qt::NoPen);
        p.setBrush(bg);
        p.drawRoundedRect(rect(), 3, 3);

        int cx = width() / 2;
        int cy = height() / 2;
        int arrowH = 7;
        int arrowHalfBase = 5;
        int barHalfH = arrowHalfBase + 2;
        int gap = 2;

        if (m_isFirst) {
            int barX = cx - arrowH / 2 - gap;
            p.setPen(QPen(fg, 1, Qt::SolidLine, Qt::FlatCap));
            p.drawLine(barX, cy - barHalfH, barX, cy + barHalfH);
            int tipX = barX + gap;
            int baseX = tipX + arrowH;
            QPoint tri[3] = { QPoint(tipX, cy), QPoint(baseX, cy - arrowHalfBase), QPoint(baseX, cy + arrowHalfBase) };
            p.setPen(Qt::NoPen);
            p.setBrush(fg);
            p.drawPolygon(tri, 3);
        } else {
            int tipX = cx + arrowH / 2 + gap;
            int baseX = tipX - arrowH;
            QPoint tri[3] = { QPoint(tipX, cy), QPoint(baseX, cy - arrowHalfBase), QPoint(baseX, cy + arrowHalfBase) };
            p.setPen(Qt::NoPen);
            p.setBrush(fg);
            p.drawPolygon(tri, 3);
            int barX = tipX + gap;
            p.setPen(QPen(fg, 1, Qt::SolidLine, Qt::FlatCap));
            p.drawLine(barX, cy - barHalfH, barX, cy + barHalfH);
        }
    }

    void enterEvent(QEnterEvent* e) override { QPushButton::enterEvent(e); update(); }
    void leaveEvent(QEvent* e) override { QPushButton::leaveEvent(e); update(); }
    void mousePressEvent(QMouseEvent* e) override { QPushButton::mousePressEvent(e); update(); }
    void mouseReleaseEvent(QMouseEvent* e) override { QPushButton::mouseReleaseEvent(e); update(); }

private:
    bool m_isFirst;
};

  
class PaginationBar : public QWidget
{
    Q_OBJECT

public:
    using GoToPageCallback = std::function<void(int page)>;

    explicit PaginationBar(QWidget* parent = nullptr)
        : QWidget(parent)
        , m_currentPage(0)
        , m_totalPages(1)
    {
        setFixedHeight(34);

        QHBoxLayout* layout = new QHBoxLayout(this);
        layout->setContentsMargins(10, 5, 10, 5);
        layout->setSpacing(0);

        m_pageInfoLabel = new QLabel(this);
        m_pageInfoLabel->setStyleSheet("color: #888888; font-size: 12px; background: transparent; border: none;");
        m_pageInfoLabel->setFixedWidth(200);
        layout->addWidget(m_pageInfoLabel);

        layout->addStretch(1);

        auto navStyle = QString(R"(
            QPushButton { background-color: #3c3c3c; color: #cccccc; border: none; border-radius: 3px; font-size: 15px; padding: 2px 8px; }
            QPushButton:hover { background-color: #6e4c9e; color: #ffffff; }
            QPushButton:pressed { background-color: #5a3d8a; }
            QPushButton:disabled { background-color: #2a2a2a; color: #555555; }
        )");

        m_firstPageBtn = new SplitIconButton(true, this);
        m_firstPageBtn->setFixedSize(32, 24);
        m_firstPageBtn->setStyleSheet(navStyle);
        connect(m_firstPageBtn, &QPushButton::clicked, this, [this]() { emitGoToPage(0); });
        layout->addWidget(m_firstPageBtn);
        layout->addSpacing(3);

        m_prev2PageBtn = new QPushButton(QString::fromUtf8("\xE2\x80\xB9\xE2\x80\xB9"), this);
        m_prev2PageBtn->setFixedSize(32, 24);
        m_prev2PageBtn->setStyleSheet(navStyle);
        connect(m_prev2PageBtn, &QPushButton::clicked, this, [this]() { emitGoToPage(m_currentPage - 2); });
        layout->addWidget(m_prev2PageBtn);
        layout->addSpacing(3);

        m_prevPageBtn = new QPushButton(QString::fromUtf8("\xE2\x80\xB9"), this);
        m_prevPageBtn->setFixedSize(32, 24);
        m_prevPageBtn->setStyleSheet(navStyle);
        connect(m_prevPageBtn, &QPushButton::clicked, this, [this]() { emitGoToPage(m_currentPage - 1); });
        layout->addWidget(m_prevPageBtn);
        layout->addSpacing(8);

        m_pageNumEdit = new PageJumpEdit(this);
        m_pageNumEdit->setJumpCallback([this](int page) {
            emitGoToPage(page - 1);  
        });
        layout->addWidget(m_pageNumEdit);
        layout->addSpacing(8);

        m_nextPageBtn = new QPushButton(QString::fromUtf8("\xE2\x80\xBA"), this);
        m_nextPageBtn->setFixedSize(32, 24);
        m_nextPageBtn->setStyleSheet(navStyle);
        connect(m_nextPageBtn, &QPushButton::clicked, this, [this]() { emitGoToPage(m_currentPage + 1); });
        layout->addWidget(m_nextPageBtn);
        layout->addSpacing(3);

        m_next2PageBtn = new QPushButton(QString::fromUtf8("\xE2\x80\xBA\xE2\x80\xBA"), this);
        m_next2PageBtn->setFixedSize(32, 24);
        m_next2PageBtn->setStyleSheet(navStyle);
        connect(m_next2PageBtn, &QPushButton::clicked, this, [this]() { emitGoToPage(m_currentPage + 2); });
        layout->addWidget(m_next2PageBtn);
        layout->addSpacing(3);

        m_lastPageBtn = new SplitIconButton(false, this);
        m_lastPageBtn->setFixedSize(32, 24);
        m_lastPageBtn->setStyleSheet(navStyle);
        connect(m_lastPageBtn, &QPushButton::clicked, this, [this]() { emitGoToPage(m_totalPages - 1); });
        layout->addWidget(m_lastPageBtn);

        layout->addStretch(1);

        m_rightLabel = new QLabel(this);
        m_rightLabel->setFixedWidth(200);
        m_rightLabel->setStyleSheet("color: #e8a855; font-size: 11px; background: transparent; border: none;");
        m_rightLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        m_rightLabel->setText(QString());
        layout->addWidget(m_rightLabel);

        setVisible(true);
    }

    void setGoToPageCallback(const GoToPageCallback& callback)
    {
        m_goToPageCallback = callback;
    }

    void setInfoText(const QString& text)
    {
        m_pageInfoLabel->setText(text);
    }

    void setRightLabelText(const QString& text)
    {
        m_rightLabel->setText(text);
    }

    void clearRightLabelText()
    {
        m_rightLabel->setText(QString());
    }

     
    QLabel* infoLabel() const { return m_pageInfoLabel; }

     
    PageJumpEdit* pageNumEdit() const { return m_pageNumEdit; }

      
    void updateState(int currentPage, int totalPages)
    {
        m_currentPage = currentPage;
        m_totalPages = totalPages;

        m_pageNumEdit->setPageInfo(currentPage + 1, totalPages);

        bool canGoPrev = (currentPage > 0);
        bool canGoNext = (currentPage < totalPages - 1);
        m_firstPageBtn->setEnabled(canGoPrev);
        m_prev2PageBtn->setEnabled(currentPage >= 2);
        m_prevPageBtn->setEnabled(canGoPrev);
        m_nextPageBtn->setEnabled(canGoNext);
        m_next2PageBtn->setEnabled(currentPage + 2 < totalPages);
        m_lastPageBtn->setEnabled(canGoNext);
    }

     
    void resetDisabled()
    {
        m_currentPage = 0;
        m_totalPages = 1;
        m_pageInfoLabel->setText(QString());
        m_pageNumEdit->setPageInfo(1, 1);
        m_firstPageBtn->setEnabled(false);
        m_prev2PageBtn->setEnabled(false);
        m_prevPageBtn->setEnabled(false);
        m_nextPageBtn->setEnabled(false);
        m_next2PageBtn->setEnabled(false);
        m_lastPageBtn->setEnabled(false);
    }

private:
    void emitGoToPage(int page)
    {
        if (m_goToPageCallback) {
            m_goToPageCallback(page);
        }
    }

    QLabel* m_pageInfoLabel;
    QLabel* m_rightLabel;
    PageJumpEdit* m_pageNumEdit;
    QPushButton* m_firstPageBtn;
    QPushButton* m_prev2PageBtn;
    QPushButton* m_prevPageBtn;
    QPushButton* m_nextPageBtn;
    QPushButton* m_next2PageBtn;
    QPushButton* m_lastPageBtn;
    int m_currentPage;
    int m_totalPages;
    GoToPageCallback m_goToPageCallback;
};

#endif 
