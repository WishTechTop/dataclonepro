/*
 * DataClonePro - Settings Dialog Implementation
 * Copyright (C) 2026
 */

#include "settingsdialog.h"
#include "darkwindow.h"
#include "core/notificationservice.h"
#include "core/schemaversionmanager.h"

#include <QtConcurrent>

#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QFormLayout>
#include <QTabWidget>
#include <QLineEdit>
#include <QSpinBox>
#include <QCheckBox>
#include <QGroupBox>
#include <QPushButton>
#include <QDialogButtonBox>
#include <QSizePolicy>
#include <QComboBox>
#include <QLabel>
#include <QFrame>
#include <QMessageBox>
#include <QTcpSocket>
#include <QApplication>
#include <QCloseEvent>
#include <QShowEvent>
#include <QTimer>
#include <QPainter>
#include <QRegularExpression>

SettingsDialog::SettingsDialog(QWidget* parent)
	: QDialog(parent)
{
	setAutoFillBackground(true);
	QPalette pal = palette();
	pal.setColor(QPalette::Window, QColor(30, 30, 30));
	setPalette(pal);

	setWindowTitle(tr("Settings"));
	setMinimumSize(650, 550);
	setupUI();
	installDarkBackground(this);
	
	loadChecksumSettings();
}

SettingsDialog::~SettingsDialog() = default;

void SettingsDialog::setupUI()
{
	setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);

	QVBoxLayout* mainLayout = new QVBoxLayout(this);

	m_tabWidget = new QTabWidget(this);
	m_tabWidget->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
	m_tabWidget->setDocumentMode(true);
	m_tabWidget->setStyleSheet(R"(
		QTabWidget { background-color: #1e1e1e; border: none; }
		QTabWidget::pane { 
			background-color: #1e1e1e; 
			border: none;
			margin: 0px;
			padding: 0px;
		}
		QTabWidget > QTabBar {
			background-color: #1e1e1e;
		}
		QTabBar {
			background-color: #1e1e1e;
			border: none;
			qproperty-drawBase: 0;
			qproperty-expanding: 0;
		}
		QTabBar::tab {
			background-color: #2d2d2d;
			color: #808080;
			padding: 8px 16px;
			border: none;
			border-top: 2px solid transparent;
			min-width: 80px;
		}
		QTabBar::tab:selected {
			background-color: #1e1e1e;
			color: #cccccc;
			border-top-color: #7c4dff;
		}
		QTabBar::tab:hover:!selected {
			background-color: #383838;
		}
	)");

	
	setupGeneralTab();

	
	setupChecksumAlgorithmTab();

	
	setupNotificationTab();

	mainLayout->addWidget(m_tabWidget);

	
	QDialogButtonBox* buttonBox = new QDialogButtonBox(
		QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
	connect(buttonBox, &QDialogButtonBox::accepted, this, [this]() {
		saveChecksumSettings();
		accept();
		});
	connect(buttonBox, &QDialogButtonBox::rejected, this, &QDialog::reject);
	mainLayout->addWidget(buttonBox);
}

void SettingsDialog::setupGeneralTab()
{
	QWidget* generalPage = new QWidget();
	QVBoxLayout* generalLayout = new QVBoxLayout(generalPage);

	
	const int LABEL_WIDTH = 180;  
	const int COMBO_WIDTH = 180;

	
	QGroupBox* uiGroup = new QGroupBox(tr("Interface Settings"), generalPage);
	QGridLayout* uiLayout = new QGridLayout(uiGroup);
	uiLayout->setColumnMinimumWidth(0, LABEL_WIDTH);  
	uiLayout->setHorizontalSpacing(10);
	uiLayout->setVerticalSpacing(8);

	
	QLabel* destCountLabel = new QLabel(tr("Default Destination Count:"), uiGroup);
	destCountLabel->setMinimumWidth(LABEL_WIDTH);
	m_defaultDestCountCombo = new QComboBox(uiGroup);
	m_defaultDestCountCombo->addItem(tr("1 Destination"), 1);
	m_defaultDestCountCombo->addItem(tr("2 Destinations"), 2);
	m_defaultDestCountCombo->addItem(tr("3 Destinations"), 3);
	m_defaultDestCountCombo->setFixedWidth(COMBO_WIDTH);
	uiLayout->addWidget(destCountLabel, 0, 0, Qt::AlignLeft | Qt::AlignVCenter);
	uiLayout->addWidget(m_defaultDestCountCombo, 0, 1, Qt::AlignLeft | Qt::AlignVCenter);

	
	QLabel* languageLabel = new QLabel(tr("Default Language:"), uiGroup);
	languageLabel->setMinimumWidth(LABEL_WIDTH);
	m_defaultLanguageCombo = new QComboBox(uiGroup);
	m_defaultLanguageCombo->addItem(tr("Chinese (中文)"), "zh");
	m_defaultLanguageCombo->addItem(tr("English"), "en");
	m_defaultLanguageCombo->setFixedWidth(COMBO_WIDTH);
	uiLayout->addWidget(languageLabel, 1, 0, Qt::AlignLeft | Qt::AlignVCenter);
	uiLayout->addWidget(m_defaultLanguageCombo, 1, 1, Qt::AlignLeft | Qt::AlignVCenter);

	QLabel* langRestartHint = new QLabel(tr("Restart required"), uiGroup);
	langRestartHint->setStyleSheet("color: #707070; font-size: 8pt;");
	uiLayout->addWidget(langRestartHint, 1, 2, Qt::AlignLeft | Qt::AlignVCenter);

	
	QLabel* showArchivedLabel = new QLabel(tr("Show Archive Tab:"), uiGroup);
	showArchivedLabel->setMinimumWidth(LABEL_WIDTH);
	m_showArchivedTabCheck = new QCheckBox(uiGroup);
	m_showArchivedTabCheck->setChecked(true);
	m_showArchivedTabCheck->setStyleSheet("QCheckBox { background: transparent; }");
	uiLayout->addWidget(showArchivedLabel, 2, 0, Qt::AlignLeft | Qt::AlignVCenter);
	uiLayout->addWidget(m_showArchivedTabCheck, 2, 1, Qt::AlignLeft | Qt::AlignVCenter);

	
	uiLayout->setColumnStretch(2, 1);

	generalLayout->addWidget(uiGroup);

	
	QGroupBox* pageGroup = new QGroupBox(tr("Pagination Settings"), generalPage);
	QGridLayout* pageLayout = new QGridLayout(pageGroup);
	pageLayout->setColumnMinimumWidth(0, LABEL_WIDTH);  
	pageLayout->setHorizontalSpacing(10);
	pageLayout->setVerticalSpacing(8);

	
	QLabel* taskPageLabel = new QLabel(tr("Task List Page Size:"), pageGroup);
	taskPageLabel->setMinimumWidth(LABEL_WIDTH);
	m_taskListPageSizeCombo = new QComboBox(pageGroup);
	m_taskListPageSizeCombo->addItem("10", 10);
	m_taskListPageSizeCombo->addItem("20", 20);
	m_taskListPageSizeCombo->addItem("30", 30);
	m_taskListPageSizeCombo->addItem("40", 40);
	m_taskListPageSizeCombo->addItem("50", 50);
	m_taskListPageSizeCombo->setCurrentIndex(1);  
	m_taskListPageSizeCombo->setFixedWidth(COMBO_WIDTH);
	pageLayout->addWidget(taskPageLabel, 0, 0, Qt::AlignLeft | Qt::AlignVCenter);
	pageLayout->addWidget(m_taskListPageSizeCombo, 0, 1, Qt::AlignLeft | Qt::AlignVCenter);

	
	QLabel* filePageLabel = new QLabel(tr("File List Page Size:"), pageGroup);
	filePageLabel->setMinimumWidth(LABEL_WIDTH);
	m_fileListPageSizeCombo = new QComboBox(pageGroup);
	m_fileListPageSizeCombo->addItem("50", 50);
	m_fileListPageSizeCombo->addItem("100", 100);
	m_fileListPageSizeCombo->addItem("200", 200);
	m_fileListPageSizeCombo->addItem("300", 300);
	m_fileListPageSizeCombo->addItem("400", 400);
	m_fileListPageSizeCombo->addItem("500", 500);
	m_fileListPageSizeCombo->setCurrentIndex(1);  
	m_fileListPageSizeCombo->setFixedWidth(COMBO_WIDTH);
	pageLayout->addWidget(filePageLabel, 1, 0, Qt::AlignLeft | Qt::AlignVCenter);
	pageLayout->addWidget(m_fileListPageSizeCombo, 1, 1, Qt::AlignLeft | Qt::AlignVCenter);

	
	pageLayout->setColumnStretch(2, 1);

	generalLayout->addWidget(pageGroup);

	
	QGroupBox* queryRangeGroup = new QGroupBox(tr("Query Date Range"), generalPage);
	QGridLayout* queryRangeLayout = new QGridLayout(queryRangeGroup);
	queryRangeLayout->setColumnMinimumWidth(0, LABEL_WIDTH);
	queryRangeLayout->setHorizontalSpacing(10);
	queryRangeLayout->setVerticalSpacing(8);

	
	QLabel* taskQueryLabel = new QLabel(tr("Task Query Range:"), queryRangeGroup);
	taskQueryLabel->setMinimumWidth(LABEL_WIDTH);
	m_taskQueryDaysRangeCombo = new QComboBox(queryRangeGroup);
	m_taskQueryDaysRangeCombo->addItem(tr("30 Days"), 30);
	m_taskQueryDaysRangeCombo->addItem(tr("1 Year"), 365);
	m_taskQueryDaysRangeCombo->addItem(tr("Unlimited"), 0);
	m_taskQueryDaysRangeCombo->setCurrentIndex(0);  
	m_taskQueryDaysRangeCombo->setFixedWidth(COMBO_WIDTH);
	queryRangeLayout->addWidget(taskQueryLabel, 0, 0, Qt::AlignLeft | Qt::AlignVCenter);
	queryRangeLayout->addWidget(m_taskQueryDaysRangeCombo, 0, 1, Qt::AlignLeft | Qt::AlignVCenter);

	
	QLabel* fileQueryLabel = new QLabel(tr("File Query Range:"), queryRangeGroup);
	fileQueryLabel->setMinimumWidth(LABEL_WIDTH);
	m_fileQueryDaysRangeCombo = new QComboBox(queryRangeGroup);
	m_fileQueryDaysRangeCombo->addItem(tr("15 Days"), 15);
	m_fileQueryDaysRangeCombo->addItem(tr("30 Days"), 30);
	m_fileQueryDaysRangeCombo->addItem(tr("60 Days"), 60);
	m_fileQueryDaysRangeCombo->setCurrentIndex(1);  
	m_fileQueryDaysRangeCombo->setFixedWidth(COMBO_WIDTH);
	queryRangeLayout->addWidget(fileQueryLabel, 1, 0, Qt::AlignLeft | Qt::AlignVCenter);
	queryRangeLayout->addWidget(m_fileQueryDaysRangeCombo, 1, 1, Qt::AlignLeft | Qt::AlignVCenter);

	queryRangeLayout->setColumnStretch(2, 1);

	generalLayout->addWidget(queryRangeGroup);

	QGroupBox* dbRecordGroup = new QGroupBox(tr("Database Records"), generalPage);
	QGridLayout* dbRecordLayout = new QGridLayout(dbRecordGroup);
	dbRecordLayout->setColumnMinimumWidth(0, LABEL_WIDTH);
	dbRecordLayout->setHorizontalSpacing(10);
	dbRecordLayout->setVerticalSpacing(8);

	QLabel* recordFileDetailsLabel = new QLabel(tr("Record File Details:"), dbRecordGroup);
	recordFileDetailsLabel->setMinimumWidth(LABEL_WIDTH);
	m_recordFileDetailsCheck = new QCheckBox(dbRecordGroup);
	m_recordFileDetailsCheck->setChecked(true);
	m_recordFileDetailsCheck->setToolTip(tr("Controls whether detailed file records are saved for new tasks. Task summary statistics are always recorded."));
	m_recordFileDetailsCheck->setStyleSheet("QCheckBox { background: transparent; }");
	dbRecordLayout->addWidget(recordFileDetailsLabel, 0, 0, Qt::AlignLeft | Qt::AlignVCenter);
	dbRecordLayout->addWidget(m_recordFileDetailsCheck, 0, 1, Qt::AlignLeft | Qt::AlignVCenter);

	QWidget* fileDetailHint = new QWidget(dbRecordGroup);
	fileDetailHint->setFixedHeight(20);
	fileDetailHint->setStyleSheet("background: transparent;");
	QHBoxLayout* hintLayout = new QHBoxLayout(fileDetailHint);
	hintLayout->setContentsMargins(12, 0, 0, 0);
	hintLayout->setSpacing(6);

	class DynamicDot : public QWidget {
	public:
		DynamicDot(QWidget* parent = nullptr) : QWidget(parent) {
			setFixedSize(10, 10);
			setAttribute(Qt::WA_TranslucentBackground);
			setProperty("filled", true);
		}
	protected:
		void paintEvent(QPaintEvent*) override {
			QPainter p(this);
			p.setRenderHint(QPainter::Antialiasing);
			bool filled = property("filled").toBool();
			if (filled) {
				p.setBrush(QColor("#e8a855"));
				p.setPen(Qt::NoPen);
			} else {
				p.setBrush(Qt::NoBrush);
				p.setPen(QPen(QColor("#e0e0e0"), 1));
			}
			p.drawEllipse(1, 1, 8, 8);
		}
	};

	m_fileDetailDot = new DynamicDot(fileDetailHint);
	hintLayout->addWidget(m_fileDetailDot);

	m_fileDetailDescLabel = new QLabel(fileDetailHint);
	m_fileDetailDescLabel->setStyleSheet("color: #909090; font-size: 8pt;");
	m_fileDetailDescLabel->setText(tr("Database will record all file details for new tasks."));
	hintLayout->addWidget(m_fileDetailDescLabel);

	hintLayout->addStretch();
	dbRecordLayout->addWidget(fileDetailHint, 0, 2, 1, 2, Qt::AlignLeft | Qt::AlignVCenter);

	connect(m_recordFileDetailsCheck, &QCheckBox::toggled, this, &SettingsDialog::onRecordFileDetailsToggled);

	dbRecordLayout->setColumnStretch(3, 1);
	generalLayout->addWidget(dbRecordGroup);

	generalLayout->addStretch();

	m_tabWidget->addTab(generalPage, tr("General"));
}

void SettingsDialog::setupNotificationTab()
{
	QWidget* notificationPage = new QWidget();
	QVBoxLayout* notificationLayout = new QVBoxLayout(notificationPage);

	
	QGroupBox* emailGroup = new QGroupBox(tr("Email Notifications"), notificationPage);
	QVBoxLayout* emailGroupLayout = new QVBoxLayout(emailGroup);

	
	m_emailEnabledCheck = new QCheckBox(tr("Enable/Disable Sending"), emailGroup);
	m_emailEnabledCheck->setChecked(true);  
	m_emailEnabledCheck->setToolTip(tr("Enable or disable email notifications"));
	connect(m_emailEnabledCheck, &QCheckBox::toggled, this, &SettingsDialog::updateEmailControlsState);
	emailGroupLayout->addWidget(m_emailEnabledCheck);

	
	QFrame* line = new QFrame(emailGroup);
	line->setFrameShape(QFrame::HLine);
	line->setFrameShadow(QFrame::Sunken);
	emailGroupLayout->addWidget(line);

	QFormLayout* emailLayout = new QFormLayout();
	emailLayout->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);
	emailLayout->setVerticalSpacing(12);

	QString lineEditBaseStyle = "border: 2px solid transparent;";

	m_smtpServerEdit = new QLineEdit(emailGroup);
	m_smtpServerEdit->setPlaceholderText(tr("smtp.qq.com"));
	m_smtpServerEdit->setStyleSheet(lineEditBaseStyle);
	emailLayout->addRow(tr("SMTP Server:"), m_smtpServerEdit);

	m_smtpPortCombo = new QComboBox(emailGroup);
	m_smtpPortCombo->addItem("25 (SMTP)", 25);
	m_smtpPortCombo->addItem("465 (SSL/TLS)", 465);
	m_smtpPortCombo->addItem("587 (STARTTLS)", 587);
	m_smtpPortCombo->setCurrentIndex(2);  
	emailLayout->addRow(tr("SMTP Port:"), m_smtpPortCombo);

	m_emailUsernameEdit = new QLineEdit(emailGroup);
	m_emailUsernameEdit->setStyleSheet(lineEditBaseStyle);
	emailLayout->addRow(tr("Sender Email:"), m_emailUsernameEdit);

	m_emailPasswordEdit = new QLineEdit(emailGroup);
	m_emailPasswordEdit->setEchoMode(QLineEdit::Password);
	m_emailPasswordEdit->setStyleSheet(lineEditBaseStyle);
	emailLayout->addRow(tr("Authorization Code:"), m_emailPasswordEdit);

	m_recipientEmailEdit = new QLineEdit(emailGroup);
	m_recipientEmailEdit->setPlaceholderText(tr("recipient@example.com"));
	m_recipientEmailEdit->setStyleSheet(lineEditBaseStyle);
	emailLayout->addRow(tr("Recipient Email:"), m_recipientEmailEdit);

	auto clearOrangeOnEdit = [](QLineEdit* edit) {
		QObject::connect(edit, &QLineEdit::textChanged, edit, [edit]() {
			edit->setStyleSheet(edit->styleSheet().replace("border: 2px solid #e8a855;", "border: 2px solid transparent;"));
			});
		};
	clearOrangeOnEdit(m_smtpServerEdit);
	clearOrangeOnEdit(m_emailUsernameEdit);
	clearOrangeOnEdit(m_emailPasswordEdit);
	clearOrangeOnEdit(m_recipientEmailEdit);

	auto clearErrorOnEdit = [this](QLineEdit* edit) {
		QObject::connect(edit, &QLineEdit::textChanged, this, [this]() {
			m_emailErrorLabel->setStyleSheet("color: #e8a855; padding: 4px 0px;");
			m_emailErrorLabel->setVisible(false);
			});
		};
	clearErrorOnEdit(m_smtpServerEdit);
	clearErrorOnEdit(m_emailUsernameEdit);
	clearErrorOnEdit(m_emailPasswordEdit);
	clearErrorOnEdit(m_recipientEmailEdit);

	emailGroupLayout->addLayout(emailLayout);

	
	QHBoxLayout* testBtnLayout = new QHBoxLayout();
	testBtnLayout->addStretch();
	m_testEmailBtn = new QPushButton(tr("Test Email"), emailGroup);
	m_testEmailBtn->setObjectName(QStringLiteral("testEmailBtn"));
	m_testEmailBtn->setToolTip(tr("Send a test email to verify settings"));
	connect(m_testEmailBtn, &QPushButton::clicked, this, &SettingsDialog::onTestEmailClicked);
	testBtnLayout->addWidget(m_testEmailBtn);
	emailGroupLayout->addLayout(testBtnLayout);

	notificationLayout->addWidget(emailGroup);

	m_emailErrorLabel = new QLabel(notificationPage);
	m_emailErrorLabel->setWordWrap(true);
	m_emailErrorLabel->setStyleSheet("color: #e8a855; padding: 4px 0px;");
	m_emailErrorLabel->setVisible(false);
	notificationLayout->addWidget(m_emailErrorLabel);
	notificationLayout->addStretch();

	m_tabWidget->addTab(notificationPage, tr("Notifications"));
}

NotificationConfig SettingsDialog::notificationConfig() const
{
	NotificationConfig config;

	
	config.emailEnabled = m_emailEnabledCheck->isChecked();
	config.smtpServer = m_smtpServerEdit->text().trimmed();
	config.smtpPort = m_smtpPortCombo->currentData().toInt();
	config.emailUsername = m_emailUsernameEdit->text().trimmed();
	config.emailPassword = m_emailPasswordEdit->text().trimmed();
	config.recipientEmail = m_recipientEmailEdit->text().trimmed();

	return config;
}

void SettingsDialog::setNotificationConfig(const NotificationConfig& config)
{
	m_emailEnabledCheck->setChecked(config.emailEnabled);
	m_smtpServerEdit->setText(config.smtpServer);

	
	int portIndex = m_smtpPortCombo->findData(config.smtpPort);
	if (portIndex >= 0) {
		m_smtpPortCombo->setCurrentIndex(portIndex);
	}
	else {
		m_smtpPortCombo->setCurrentIndex(2);  
	}

	m_emailUsernameEdit->setText(config.emailUsername);
	m_emailPasswordEdit->setText(config.emailPassword);
	m_recipientEmailEdit->setText(config.recipientEmail);

	
	updateEmailControlsState();
}

AppSettings SettingsDialog::appSettings() const
{
	AppSettings settings;

	settings.defaultDestinationCount = m_defaultDestCountCombo->currentData().toInt();
	settings.defaultChecksumAlgorithm = static_cast<ChecksumAlgorithm>(m_defaultAlgorithmCombo->currentData().toInt());
	settings.taskListPageSize = m_taskListPageSizeCombo->currentData().toInt();
	settings.fileListPageSize = m_fileListPageSizeCombo->currentData().toInt();
	settings.defaultLanguage = m_defaultLanguageCombo->currentData().toString();
	settings.showArchivedTab = m_showArchivedTabCheck->isChecked();
	settings.taskQueryDaysRange = m_taskQueryDaysRangeCombo->currentData().toInt();
	settings.fileQueryDaysRange = m_fileQueryDaysRangeCombo->currentData().toInt();
	settings.recordFileDetails = m_recordFileDetailsCheck->isChecked();

	return settings;
}

void SettingsDialog::setAppSettings(const AppSettings& settings)
{
	
	int destIndex = m_defaultDestCountCombo->findData(settings.defaultDestinationCount);
	if (destIndex >= 0) m_defaultDestCountCombo->setCurrentIndex(destIndex);

	
	int checksumIndex = m_defaultAlgorithmCombo->findData(static_cast<int>(settings.defaultChecksumAlgorithm));
	if (checksumIndex >= 0) m_defaultAlgorithmCombo->setCurrentIndex(checksumIndex);

	
	int taskPageIndex = m_taskListPageSizeCombo->findData(settings.taskListPageSize);
	if (taskPageIndex >= 0) m_taskListPageSizeCombo->setCurrentIndex(taskPageIndex);

	
	int filePageIndex = m_fileListPageSizeCombo->findData(settings.fileListPageSize);
	if (filePageIndex >= 0) m_fileListPageSizeCombo->setCurrentIndex(filePageIndex);

	
	int langIndex = m_defaultLanguageCombo->findData(settings.defaultLanguage);
	if (langIndex >= 0) m_defaultLanguageCombo->setCurrentIndex(langIndex);

	
	m_showArchivedTabCheck->setChecked(settings.showArchivedTab);

	
	int taskQueryIndex = m_taskQueryDaysRangeCombo->findData(settings.taskQueryDaysRange);
	if (taskQueryIndex >= 0) m_taskQueryDaysRangeCombo->setCurrentIndex(taskQueryIndex);

	
	int fileQueryIndex = m_fileQueryDaysRangeCombo->findData(settings.fileQueryDaysRange);
	if (fileQueryIndex >= 0) m_fileQueryDaysRangeCombo->setCurrentIndex(fileQueryIndex);

	m_recordFileDetailsCheck->setChecked(settings.recordFileDetails);
}

void SettingsDialog::onRecordFileDetailsToggled(bool checked)
{
	if (m_fileDetailDot) {
		m_fileDetailDot->setProperty("filled", checked);
		m_fileDetailDot->update();
	}
	if (checked) {
		m_fileDetailDescLabel->setText(tr("Database will record all file details for new tasks."));
	} else {
		m_fileDetailDescLabel->setText(tr("Database will not record file details for new tasks, only task summary information."));
	}
}

void SettingsDialog::onTestEmailClicked()
{
	if (m_emailTestBusy || m_shuttingDown.load(std::memory_order_acquire)) return;

	QString smtpServer = m_smtpServerEdit->text().trimmed();
	QString recipient = m_recipientEmailEdit->text().trimmed();
	QString username = m_emailUsernameEdit->text().trimmed();

	QString normalStyle;
	QString orangeStyle = "border: 2px solid #e8a855;";
	QString transparentStyle = "border: 2px solid transparent;";

	auto resetFieldStyle = [&orangeStyle, &transparentStyle](QLineEdit* edit) {
		edit->setStyleSheet(edit->styleSheet().replace(orangeStyle, transparentStyle));
		};

	resetFieldStyle(m_smtpServerEdit);
	resetFieldStyle(m_emailUsernameEdit);
	resetFieldStyle(m_emailPasswordEdit);
	resetFieldStyle(m_recipientEmailEdit);

	m_emailErrorLabel->setStyleSheet("color: #e8a855; padding: 4px 0px;");
	m_emailErrorLabel->setVisible(false);

	QString password = m_emailPasswordEdit->text().trimmed();

	bool hasEmpty = false;
	if (smtpServer.isEmpty()) {
		m_smtpServerEdit->setStyleSheet(m_smtpServerEdit->styleSheet() + orangeStyle);
		hasEmpty = true;
	}
	if (username.isEmpty()) {
		m_emailUsernameEdit->setStyleSheet(m_emailUsernameEdit->styleSheet() + orangeStyle);
		hasEmpty = true;
	}
	if (password.isEmpty()) {
		m_emailPasswordEdit->setStyleSheet(m_emailPasswordEdit->styleSheet() + orangeStyle);
		hasEmpty = true;
	}
	if (recipient.isEmpty()) {
		m_recipientEmailEdit->setStyleSheet(m_recipientEmailEdit->styleSheet() + orangeStyle);
		hasEmpty = true;
	}
	if (hasEmpty) {
		m_emailErrorLabel->setText(tr("Please fill in all required fields."));
		m_emailErrorLabel->setVisible(true);
		return;
	}

	QRegularExpression emailRegex(R"(^[a-zA-Z0-9._%+-]+@[a-zA-Z0-9.-]+\.[a-zA-Z]{2,}$)");
	QRegularExpression serverRegex(R"(^([a-zA-Z0-9]([a-zA-Z0-9-]{0,61}[a-zA-Z0-9])?\.)*[a-zA-Z0-9]([a-zA-Z0-9-]{0,61}[a-zA-Z0-9])?$)");
	QRegularExpression ipv4Regex(R"(^(\d{1,3}\.){3}\d{1,3}$)");

	bool hasFormatError = false;
	if (!emailRegex.match(username).hasMatch()) {
		m_emailUsernameEdit->setStyleSheet(m_emailUsernameEdit->styleSheet() + orangeStyle);
		hasFormatError = true;
	}
	if (!emailRegex.match(recipient).hasMatch()) {
		m_recipientEmailEdit->setStyleSheet(m_recipientEmailEdit->styleSheet() + orangeStyle);
		hasFormatError = true;
	}
	if (!serverRegex.match(smtpServer).hasMatch() && !ipv4Regex.match(smtpServer).hasMatch()) {
		m_smtpServerEdit->setStyleSheet(m_smtpServerEdit->styleSheet() + orangeStyle);
		hasFormatError = true;
	}

	if (hasFormatError) {
		QStringList errorDetails;
		if (!emailRegex.match(username).hasMatch()) {
			errorDetails << tr("Sender email format is invalid. Please enter a valid email address (e.g., user@example.com).");
		}
		if (!emailRegex.match(recipient).hasMatch()) {
			errorDetails << tr("Recipient email format is invalid. Please enter a valid email address (e.g., recipient@example.com).");
		}
		if (!serverRegex.match(smtpServer).hasMatch() && !ipv4Regex.match(smtpServer).hasMatch()) {
			errorDetails << tr("SMTP server address format is invalid. Please enter a valid domain name (e.g., smtp.qq.com) or IP address.");
		}
		m_emailErrorLabel->setText(errorDetails.join("\n"));
		m_emailErrorLabel->setVisible(true);
		return;
	}

	int smtpPort = m_smtpPortCombo->currentData().toInt();

	m_emailTestBusy = true;
	const quint64 testGeneration = ++m_emailTestGeneration;
	m_testEmailBtn->setEnabled(false);
	m_testEmailBtn->setText(tr("Checking..."));

	QString capturedSmtpServer = smtpServer;
	int capturedSmtpPort = smtpPort;

	
	NotificationConfig testConfig;
	testConfig.emailEnabled = true;
	testConfig.smtpServer = smtpServer;
	testConfig.smtpPort = smtpPort;
	testConfig.emailUsername = username;
	testConfig.emailPassword = password;
	testConfig.recipientEmail = recipient;

	QPointer<SettingsDialog> self = this;
	(void)QtConcurrent::run([self, capturedSmtpServer, capturedSmtpPort, testConfig, testGeneration]() {
		if (!self) return;
		if (self->m_shuttingDown.load(std::memory_order_acquire)) {
			QMetaObject::invokeMethod(self, [self, testGeneration]() {
				if (!self || self->m_emailTestGeneration != testGeneration) return;
				self->m_emailTestBusy = false;
				self->updateEmailControlsState();
				self->m_testEmailBtn->setText(SettingsDialog::tr("Test Email"));
			}, Qt::QueuedConnection);
			return;
		}
		QTcpSocket socket;
		socket.connectToHost(capturedSmtpServer, capturedSmtpPort);
		bool connected = socket.waitForConnected(5000);
		socket.disconnectFromHost();
		if (socket.state() != QAbstractSocket::UnconnectedState) {
			socket.waitForDisconnected(1000);
		}

		QMetaObject::invokeMethod(self, [self, connected, capturedSmtpServer, capturedSmtpPort, testConfig, testGeneration]() {
			if (!self || self->m_emailTestGeneration != testGeneration) return;
			if (!connected) {
				
				
				
				self->m_emailTestBusy = false;
				self->updateEmailControlsState();
				self->m_testEmailBtn->setText(SettingsDialog::tr("Test Email"));
				self->m_emailErrorLabel->setText(SettingsDialog::tr("Cannot connect to SMTP server. Please check your network connection, SMTP server address and port. (Server: %1, Port: %2)").arg(capturedSmtpServer).arg(capturedSmtpPort));
				self->m_emailErrorLabel->setVisible(true);
				return;
			}

			self->m_testEmailBtn->setText(SettingsDialog::tr("Sending..."));

			QPointer<NotificationService> testService = new NotificationService(testConfig, self);

			auto signalEmitted = QSharedPointer<bool>::create(false);

			connect(testService, &NotificationService::notificationSent, self, [self, testService, signalEmitted, testGeneration](const QString& type) {
				Q_UNUSED(type);
				if (!self || self->m_emailTestGeneration != testGeneration) {
					if (testService) testService->deleteLater();
					return;
				}
				if (*signalEmitted) return;
				*signalEmitted = true;
				
				
				
				self->m_emailTestBusy = false;
				self->updateEmailControlsState();
				self->m_testEmailBtn->setText(SettingsDialog::tr("Test Email"));
				self->m_emailErrorLabel->setStyleSheet("color: #4CAF50; padding: 4px 0px;");
				self->m_emailErrorLabel->setText(SettingsDialog::tr("Test email sent successfully!"));
				self->m_emailErrorLabel->setVisible(true);
				testService->deleteLater();
			});

			connect(testService, &NotificationService::notificationFailed, self, [self, testService, signalEmitted, testGeneration](const QString& type, const QString& error) {
				Q_UNUSED(type);
				if (!self || self->m_emailTestGeneration != testGeneration) {
					if (testService) testService->deleteLater();
					return;
				}
				if (*signalEmitted) return;
				*signalEmitted = true;
				
				
				
				self->m_emailTestBusy = false;
				self->updateEmailControlsState();
				self->m_testEmailBtn->setText(SettingsDialog::tr("Test Email"));
				self->m_emailErrorLabel->setStyleSheet("color: #e8a855; padding: 4px 0px;");
				self->m_emailErrorLabel->setText(SettingsDialog::tr("Test email failed: %1").arg(error));
				self->m_emailErrorLabel->setVisible(true);
				testService->deleteLater();
			});

			QTimer::singleShot(30000, self, [self, testService, signalEmitted, testGeneration]() {
				if (!self || self->m_emailTestGeneration != testGeneration) {
					if (testService) testService->deleteLater();
					return;
				}
				if (*signalEmitted) return;
				*signalEmitted = true;
				
				
				
				self->m_emailTestBusy = false;
				self->updateEmailControlsState();
				self->m_testEmailBtn->setText(SettingsDialog::tr("Test Email"));
				self->m_emailErrorLabel->setStyleSheet("color: #e8a855; padding: 4px 0px;");
				self->m_emailErrorLabel->setText(SettingsDialog::tr("Test email timed out. Please check your SMTP server settings."));
				self->m_emailErrorLabel->setVisible(true);
				testService->deleteLater();
			});

			QString subject = SettingsDialog::tr("DataClonePro Test Email");
			QString body = SettingsDialog::tr("DataClonePro software, email notification test, test successful!");
			testService->sendEmail(subject, body);
		}, Qt::QueuedConnection);
	});
}



void SettingsDialog::updateEmailControlsState()
{
	bool enabled = m_emailEnabledCheck->isChecked();

	m_smtpServerEdit->setEnabled(enabled);
	m_smtpPortCombo->setEnabled(enabled);
	m_emailUsernameEdit->setEnabled(enabled);
	m_emailPasswordEdit->setEnabled(enabled);
	m_recipientEmailEdit->setEnabled(enabled);
	m_testEmailBtn->setEnabled(enabled && !m_emailTestBusy);
}




struct AlgorithmInfo {
	ChecksumAlgorithm type;
	const char* displayName;
	const char* speedDesc;     
	const char* securityDesc;  
	const char* recommend;     
};




static const AlgorithmInfo kAlgorithmInfos[] = {
	{ ChecksumAlgorithm::MD5,      "MD5",      "Slow",      "Fair",      "High compatibility" },
	{ ChecksumAlgorithm::XXH64,   "XXH64",    "Fast",      "Good",      "Fast checksum" },
	{ ChecksumAlgorithm::XXH3,     "XXH3",     "Very fast", "Good+",     "High-speed checksum" },
	{ ChecksumAlgorithm::XXH128,   "XXH128",   "Fast",      "High",      "Large file fast checksum" },
	{ ChecksumAlgorithm::BLAKE3,   "BLAKE3",   "Fast",      "Very high", "New standard, incompatible with ASC MHL" },
	{ ChecksumAlgorithm::SHA256,   "SHA-256",  "Slow",      "Very high", "Long-term archival" },
	{ ChecksumAlgorithm::FileSize, "FileSize", "Instant",   "None",      "Not recommended" },
};

static const int kAlgorithmCount = 7;




static QString trAlgorithmSpeed(ChecksumAlgorithm type)
{
	switch (type) {
	case ChecksumAlgorithm::MD5:      return SettingsDialog::tr("Slow");
	case ChecksumAlgorithm::XXH64:    return SettingsDialog::tr("Fast");
	case ChecksumAlgorithm::XXH3:     return SettingsDialog::tr("Very fast");
	case ChecksumAlgorithm::XXH128:   return SettingsDialog::tr("Fast");
	case ChecksumAlgorithm::BLAKE3:   return SettingsDialog::tr("Fast");
	case ChecksumAlgorithm::SHA256:   return SettingsDialog::tr("Slow");
	case ChecksumAlgorithm::FileSize: return SettingsDialog::tr("Instant");
	}
	return QString();
}

static QString trAlgorithmSecurity(ChecksumAlgorithm type)
{
	switch (type) {
	case ChecksumAlgorithm::MD5:      return SettingsDialog::tr("Fair");
	case ChecksumAlgorithm::XXH64:    return SettingsDialog::tr("Good");
	case ChecksumAlgorithm::XXH3:     return SettingsDialog::tr("Good+");
	case ChecksumAlgorithm::XXH128:   return SettingsDialog::tr("High");
	case ChecksumAlgorithm::BLAKE3:   return SettingsDialog::tr("Very high");
	case ChecksumAlgorithm::SHA256:   return SettingsDialog::tr("Very high");
	case ChecksumAlgorithm::FileSize: return SettingsDialog::tr("None");
	}
	return QString();
}

static QString trAlgorithmRecommend(ChecksumAlgorithm type)
{
	switch (type) {
	case ChecksumAlgorithm::MD5:      return SettingsDialog::tr("High compatibility");
	case ChecksumAlgorithm::XXH64:    return SettingsDialog::tr("Fast checksum");
	case ChecksumAlgorithm::XXH3:     return SettingsDialog::tr("High-speed checksum");
	case ChecksumAlgorithm::XXH128:   return SettingsDialog::tr("Large file fast checksum");
	case ChecksumAlgorithm::BLAKE3:   return SettingsDialog::tr("New standard, incompatible with ASC MHL");
	case ChecksumAlgorithm::SHA256:   return SettingsDialog::tr("Long-term archival");
	case ChecksumAlgorithm::FileSize: return SettingsDialog::tr("Not recommended");
	}
	return QString();
}

void SettingsDialog::setupChecksumAlgorithmTab()
{
	QWidget* checksumPage = new QWidget();
	QVBoxLayout* checksumLayout = new QVBoxLayout(checksumPage);

	
	QGroupBox* visibleGroup = new QGroupBox(tr("Visible Algorithms"), checksumPage);
	QVBoxLayout* visibleLayout = new QVBoxLayout(visibleGroup);

	QLabel* visibleHint = new QLabel(
		tr("Select checksum algorithms to show in the task configuration dropdown:"),
		visibleGroup);
	visibleHint->setStyleSheet("color: #969696; font-size: 9pt; padding-bottom: 4px;");
	visibleHint->setWordWrap(true);
	visibleLayout->addWidget(visibleHint);

	
	QGridLayout* algoGrid = new QGridLayout();
	algoGrid->setHorizontalSpacing(8);
	algoGrid->setVerticalSpacing(12);

	
	algoGrid->setColumnMinimumWidth(0, 280);
	algoGrid->setColumnStretch(0, 1);

	
	algoGrid->setColumnMinimumWidth(1, 90);
	algoGrid->setColumnMinimumWidth(2, 120);
	algoGrid->setColumnMinimumWidth(3, 200);

	const QString descStyle = "color: #888888; font-size: 9pt;";

	m_algorithmCheckboxes.clear();
	for (int i = 0; i < kAlgorithmCount; ++i) {
		
		QCheckBox* cb = new QCheckBox(kAlgorithmInfos[i].displayName, visibleGroup);
		cb->setProperty("algorithmType", static_cast<int>(kAlgorithmInfos[i].type));
		cb->setStyleSheet("QCheckBox { background: transparent; }");
		connect(cb, &QCheckBox::checkStateChanged, this, &SettingsDialog::onAlgorithmCheckChanged);
		algoGrid->addWidget(cb, i, 0, Qt::AlignLeft | Qt::AlignVCenter);
		m_algorithmCheckboxes.append(cb);

		
		QLabel* speedLabel = new QLabel(tr("Speed: %1").arg(trAlgorithmSpeed(kAlgorithmInfos[i].type)), visibleGroup);
		speedLabel->setStyleSheet(descStyle);
		algoGrid->addWidget(speedLabel, i, 1, Qt::AlignLeft | Qt::AlignVCenter);

		
		QLabel* secLabel = new QLabel(tr("Safety: %1").arg(trAlgorithmSecurity(kAlgorithmInfos[i].type)), visibleGroup);
		secLabel->setStyleSheet(descStyle);
		algoGrid->addWidget(secLabel, i, 2, Qt::AlignLeft | Qt::AlignVCenter);

		
		QLabel* recLabel = new QLabel(tr("Note: %1").arg(trAlgorithmRecommend(kAlgorithmInfos[i].type)), visibleGroup);
		recLabel->setStyleSheet(descStyle);
		algoGrid->addWidget(recLabel, i, 3, Qt::AlignLeft | Qt::AlignVCenter);
	}

	visibleLayout->addLayout(algoGrid);

	checksumLayout->addWidget(visibleGroup);

	
	QGroupBox* defaultGroup = new QGroupBox(tr("Default Algorithm"), checksumPage);
	QHBoxLayout* defaultLayout = new QHBoxLayout(defaultGroup);

	QLabel* defaultLabel = new QLabel(tr("Default checksum algorithm:"), defaultGroup);
	defaultLabel->setStyleSheet("color: #cccccc;");
	defaultLayout->addWidget(defaultLabel);

	m_defaultAlgorithmCombo = new QComboBox(defaultGroup);
	m_defaultAlgorithmCombo->setFixedWidth(200);
	defaultLayout->addWidget(m_defaultAlgorithmCombo);
	defaultLayout->addStretch();

	checksumLayout->addWidget(defaultGroup);
	checksumLayout->addStretch();

	m_tabWidget->addTab(checksumPage, tr("Checksum"));
}

void SettingsDialog::loadChecksumSettings()
{
	auto& svm = SchemaVersionManager::instance();

	
	QList<ChecksumAlgorithm> visibleAlgorithms = svm.getVisibleAlgorithms();

	
	for (QCheckBox* cb : m_algorithmCheckboxes) {
		cb->blockSignals(true);
	}

	
	for (QCheckBox* cb : m_algorithmCheckboxes) {
		auto type = static_cast<ChecksumAlgorithm>(cb->property("algorithmType").toInt());
		cb->setChecked(visibleAlgorithms.contains(type));
	}

	
	for (QCheckBox* cb : m_algorithmCheckboxes) {
		cb->blockSignals(false);
	}

	
	ChecksumAlgorithm defaultAlgo = svm.getDefaultAlgorithm();

	
	m_defaultAlgorithmCombo->blockSignals(true);
	m_defaultAlgorithmCombo->clear();
	for (int i = 0; i < kAlgorithmCount; ++i) {
		if (visibleAlgorithms.contains(kAlgorithmInfos[i].type)) {
			
			m_defaultAlgorithmCombo->addItem(
				QString::fromLatin1(kAlgorithmInfos[i].displayName),
				static_cast<int>(kAlgorithmInfos[i].type));
		}
	}

	
	int defaultIndex = m_defaultAlgorithmCombo->findData(static_cast<int>(defaultAlgo));
	if (defaultIndex >= 0) {
		m_defaultAlgorithmCombo->setCurrentIndex(defaultIndex);
	}
	m_defaultAlgorithmCombo->blockSignals(false);

	
	onAlgorithmCheckChanged();
}

void SettingsDialog::onAlgorithmCheckChanged()
{
	
	QList<ChecksumAlgorithm> checkedAlgorithms;
	QCheckBox* lastCheckedBox = nullptr;
	for (QCheckBox* cb : m_algorithmCheckboxes) {
		if (cb->isChecked()) {
			checkedAlgorithms.append(
				static_cast<ChecksumAlgorithm>(cb->property("algorithmType").toInt()));
			lastCheckedBox = cb;
		}
	}

	
	if (checkedAlgorithms.isEmpty() && !m_algorithmCheckboxes.isEmpty()) {
		QCheckBox* first = m_algorithmCheckboxes.first();
		first->blockSignals(true);
		first->setChecked(true);
		first->blockSignals(false);
		checkedAlgorithms.append(
			static_cast<ChecksumAlgorithm>(first->property("algorithmType").toInt()));
		lastCheckedBox = first;
	}

	
	
	for (QCheckBox* cb : m_algorithmCheckboxes) {
		if (cb->isChecked() && checkedAlgorithms.size() == 1) {
			
			cb->setEnabled(false);
			cb->setStyleSheet(
				"QCheckBox { background: transparent; }"
				"QCheckBox:disabled { color: #cccccc; }"
				"QCheckBox::indicator:disabled:checked { "
				"    background-color: #7c4dff; border: 1px solid #7c4dff; "
				"    image: url(none); "
				"}"
			);
		}
		else {
			cb->setEnabled(true);
			cb->setStyleSheet("QCheckBox { background: transparent; }");
		}
	}

	
	ChecksumAlgorithm currentDefault = static_cast<ChecksumAlgorithm>(
		m_defaultAlgorithmCombo->currentData().toInt());

	
	m_defaultAlgorithmCombo->blockSignals(true);
	m_defaultAlgorithmCombo->clear();
	for (int i = 0; i < kAlgorithmCount; ++i) {
		if (checkedAlgorithms.contains(kAlgorithmInfos[i].type)) {
			
			m_defaultAlgorithmCombo->addItem(
				QString::fromLatin1(kAlgorithmInfos[i].displayName),
				static_cast<int>(kAlgorithmInfos[i].type));
		}
	}

	
	int defaultIndex = m_defaultAlgorithmCombo->findData(static_cast<int>(currentDefault));
	if (defaultIndex >= 0) {
		m_defaultAlgorithmCombo->setCurrentIndex(defaultIndex);
	}
	else {
		if (m_defaultAlgorithmCombo->count() > 0) {
			m_defaultAlgorithmCombo->setCurrentIndex(0);
		}
	}
	m_defaultAlgorithmCombo->blockSignals(false);
}

void SettingsDialog::saveChecksumSettings()
{
	auto& svm = SchemaVersionManager::instance();

	
	QList<ChecksumAlgorithm> visibleAlgorithms;
	for (QCheckBox* cb : m_algorithmCheckboxes) {
		if (cb->isChecked()) {
			visibleAlgorithms.append(
				static_cast<ChecksumAlgorithm>(cb->property("algorithmType").toInt()));
		}
	}

	
	svm.setVisibleAlgorithms(visibleAlgorithms);

	
	if (m_defaultAlgorithmCombo->currentIndex() >= 0) {
		auto defaultAlgo = static_cast<ChecksumAlgorithm>(
			m_defaultAlgorithmCombo->currentData().toInt());
		svm.setDefaultAlgorithm(defaultAlgo);
	}
}

void SettingsDialog::closeEvent(QCloseEvent* event)
{
	m_shuttingDown.store(true, std::memory_order_release);
	
	
	++m_emailTestGeneration;
	m_emailTestBusy = false;
	m_testEmailBtn->setText(tr("Test Email"));
	
	updateEmailControlsState();
	event->accept();
}

void SettingsDialog::done(int result)
{
	
	
	if (result == QDialog::Accepted) {
#ifdef Q_OS_WIN
		if (m_emailPasswordEdit->text().toStdWString().size() > 1280) {
			m_emailErrorLabel->setText(tr("Password is too long: Windows Credential Manager allows at most 1280 characters."));
			m_emailErrorLabel->setVisible(true);
			m_emailPasswordEdit->setFocus();
			return;
		}
#endif
	}
	++m_emailTestGeneration;
	m_emailTestBusy = false;
	m_testEmailBtn->setText(tr("Test Email"));
	updateEmailControlsState();
	QDialog::done(result);
}

void SettingsDialog::showEvent(QShowEvent* event)
{
	m_shuttingDown.store(false, std::memory_order_release);
	setDarkWindowBackground(this);
	loadChecksumSettings();

	m_emailErrorLabel->setVisible(false);
	m_emailErrorLabel->setStyleSheet("color: #e8a855; padding: 4px 0px;");
	QString transparentStyle = "border: 2px solid transparent;";
	m_smtpServerEdit->setStyleSheet(m_smtpServerEdit->styleSheet().replace("border: 2px solid #e8a855;", transparentStyle));
	m_emailUsernameEdit->setStyleSheet(m_emailUsernameEdit->styleSheet().replace("border: 2px solid #e8a855;", transparentStyle));
	m_emailPasswordEdit->setStyleSheet(m_emailPasswordEdit->styleSheet().replace("border: 2px solid #e8a855;", transparentStyle));
	m_recipientEmailEdit->setStyleSheet(m_recipientEmailEdit->styleSheet().replace("border: 2px solid #e8a855;", transparentStyle));

	QDialog::showEvent(event);
	QTimer::singleShot(30, this, [this]() {
		showDarkWindow(this);
		});
}
