/*
 * DataClonePro - Task Configuration Panel
 * Copyright (C) 2026
 */

#ifndef TASKCONFIGPANEL_H
#define TASKCONFIGPANEL_H

#include <QWidget>
#include <QLineEdit>
#include <QTreeView>
#include <QPainter>
#include <QPainterPath>
#include <QMimeData>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QDir>
#include <QPixmap>
#include <QColor>
#include <QSet>
#include <QFuture>
#include <atomic>
#include <memory>
#include "models/datamodels.h"

#ifdef Q_OS_MAC
class MacOSDeviceMonitor;
struct DeviceInfo;
#endif

class QComboBox;
class QCheckBox;
class QGroupBox;
class QSpinBox;
class QPushButton;
class QLabel;
class QHBoxLayout;
class QGridLayout;
class QFileSystemModel;
class QFileSystemWatcher;
class QMenu;
class QTimer;
class QSortFilterProxyModel;
class TaskManager;




class ArrowTreeView : public QTreeView
{
public:
    using QTreeView::QTreeView;

protected:
    void drawBranches(QPainter* painter, const QRect& rect, const QModelIndex& index) const override
    {
        
        const bool selected = selectionModel() && selectionModel()->isSelected(index);
        painter->fillRect(rect, selected ? QColor(0x6e, 0x4c, 0x9e) : QColor(0x1e, 0x1e, 0x1e));

        if (!model()->hasChildren(index)) return;

        
        const bool expanded = isExpanded(index);
        QPainterPath tri;
        if (expanded) {
            tri.moveTo(1.5, 3.0);
            tri.lineTo(5.0, 7.5);
            tri.lineTo(8.5, 3.0);
        }
        else {
            tri.moveTo(3.0, 1.5);
            tri.lineTo(7.5, 5.0);
            tri.lineTo(3.0, 8.5);
        }
        tri.closeSubpath();

        const int size = 10;  
        const int ox = rect.left() + (rect.width() - size) / 2;
        const int oy = rect.top() + (rect.height() - size) / 2;
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);
        painter->translate(ox, oy);
        painter->setPen(Qt::NoPen);
        painter->setBrush(expanded ? QColor("#cccccc") : QColor("#999999"));
        painter->drawPath(tri);
        painter->restore();
    }
};


class DropLineEdit : public QLineEdit
{
    Q_OBJECT
public:
    explicit DropLineEdit(QWidget* parent = nullptr) : QLineEdit(parent) {
        setAcceptDrops(true);
        setReadOnly(true);
    }

    bool m_acceptDirsOnly = false;
    
signals:
    void pathDropped(const QString& path);
    
protected:
    void focusInEvent(QFocusEvent* event) override {
        clearFocus();
        event->ignore();
    }
    void dragEnterEvent(QDragEnterEvent* event) override {
        if (event->mimeData()->hasUrls() || event->mimeData()->hasText()) {
            event->setDropAction(Qt::CopyAction);
            event->accept();
        }
    }
    void dragMoveEvent(QDragMoveEvent* event) override {
        if (event->mimeData()->hasUrls() || event->mimeData()->hasText()) {
            event->setDropAction(Qt::CopyAction);
            event->accept();
        }
    }
    void dropEvent(QDropEvent* event) override {
        QString path;
        if (event->mimeData()->hasUrls()) {
            QList<QUrl> urls = event->mimeData()->urls();
            if (!urls.isEmpty()) {
                path = urls.first().toLocalFile();
            }
        } else if (event->mimeData()->hasText()) {
            path = event->mimeData()->text();
        }
        if (!path.isEmpty()) {
            if (m_acceptDirsOnly && QFileInfo::exists(path) && !QFileInfo(path).isDir()) {
                path = QFileInfo(path).absolutePath();
            }
            setText(QDir::toNativeSeparators(path));
            emit pathDropped(path);
        }
        event->setDropAction(Qt::CopyAction);
        event->accept();
    }
};

class TaskConfigPanel : public QWidget
{
    Q_OBJECT

public:
    explicit TaskConfigPanel(QWidget *parent = nullptr);
    ~TaskConfigPanel();

    bool eventFilter(QObject* watched, QEvent* event) override;

    TaskConfig getTaskConfig() const;
    void setTaskConfig(const TaskConfig& config);
    void clearForm();
    
    bool isFormBlank() const;

    
    void onDriveChanged();

      
    void releaseDriveHandle(const QString& drive);

    void refreshChecksumAlgorithms();
    
    void removeTemporarilyShownChecksums();
    void releaseAllDriveHandles();

    void unmarkDriveAsRemoved(const QString& driveRoot);
    bool isDriveManuallyRemoved(const QString& driveRoot) const;

      
    void setTaskManager(TaskManager* taskManager);

#ifdef Q_OS_MAC
      
    void setDeviceMonitor(class MacOSDeviceMonitor* monitor) { m_deviceMonitor = monitor; }
#endif

      
    void applyDefaultSettings(const AppSettings& settings);
    
      
    void setEmailEnabled(bool enabled);
    
      
    void setInfoMessage(const QString& message, bool isWarning = false);

      
    void setInfoMessageWithColor(const QString& message, const QString& color);
    
      
    void clearInfoMessage();
    
      
    bool isTaskNameLengthValid() const;
    
      
    void truncateTaskName();

      
    static QString getDriveRoot(const QString& path);
    static bool isTaskOnDrive(const TaskConfig& config, const QString& drivePath);

signals:
    void createTaskRequested();
    void warningMessageChanged(const QString& message);  

private slots:
    void onAddDest2();
    void onAddDest3();
    void onRemoveDest2();
    void onRemoveDest3();
    void onNotificationCheckChanged(bool checked);
    void onCreateButtonClicked();

private:
    void setupUI();
    void updateDestinationVisibility();
    void showDest2Row(bool show);
    void showDest3Row(bool show);
    void updateParallelCopyLabel();

    void autoAppendSourceDirToDestinations();
    void autoAppendSourceDirToSingleDest(DropLineEdit* destEdit);
    
    
    QString getSourceDirName() const;
    
    QString appendSourceDirName(const QString& destPath) const;
    
    QString ensureSourceDirAppended(const QString& destPath) const;
    
    
    QLineEdit* m_taskNameEdit;
    DropLineEdit* m_sourcePathEdit;
    DropLineEdit* m_dest1PathEdit;
    DropLineEdit* m_dest2PathEdit;
    DropLineEdit* m_dest3PathEdit;
    
    
    ArrowTreeView* m_dirTreeView;
    QFileSystemModel* m_fileSystemModel;
    QTimer* m_dirTreeScrollBarHideTimer = nullptr;
    bool m_dirTreeScrollBarVisible = false;
#ifdef Q_OS_MAC
    QSortFilterProxyModel* m_volumesProxyModel;
#endif
    QGridLayout* m_formGrid;
    
    
    QLabel* m_dest1Label;
    QLabel* m_dest2Label;
    QLabel* m_dest3Label;
    
    
    QPushButton* m_addDest2Btn;
    QPushButton* m_addDest3Btn;
    QPushButton* m_removeDest2Btn;
    QPushButton* m_removeDest3Btn;
    
    
    QWidget* m_dest2BtnContainer;
    QWidget* m_dest3BtnContainer;
    
    
    QHBoxLayout* m_dest1Row;
    QHBoxLayout* m_dest2Row;
    QHBoxLayout* m_dest3Row;
    
    
    QComboBox* m_checksumCombo;
    QWidget* m_macFocusSink = nullptr;
    QCheckBox* m_skipIdenticalCheck;
    
    
    QCheckBox* m_keepSourceDirNameCheck;

    
    QCheckBox* m_parallelCopyCheck;
    
    
    QCheckBox* m_notificationCheck;
    
    
    QPushButton* m_createButton;
    QPushButton* m_clearBtn;  
    
    
    QLabel* m_infoIcon;     
    QLabel* m_infoPrefix;
    QLabel* m_warningLabel;
    
    
    bool m_emailEnabled = true;

    
    TaskManager* m_taskManager = nullptr;

#ifdef Q_OS_MAC
    
    class MacOSDeviceMonitor* m_deviceMonitor = nullptr;
    QTimer* m_refreshDebounceTimer;
    QFileSystemWatcher* m_volumesWatcher = nullptr;
    QSet<QString> m_processedMacUnmounts;
#endif

    
    QString m_savedSelectedPath;
    QSet<QString> m_savedExpandedPaths;
    bool m_isRefreshing = false;
    
    int m_defaultChecksumValue = -1;
    bool m_defaultDest2Visible = false;
    bool m_defaultDest3Visible = false;
    bool m_pendingRefresh = false;  

    
    QSet<QString> m_manuallyRemovedDrives;
    void markDriveAsRemoved(const QString& driveRoot);

    
    
    
    
    QFuture<void> m_ejectFuture;
    std::shared_ptr<std::atomic<bool>> m_ejectCancelled =
        std::make_shared<std::atomic<bool>>(false);

    
    friend class TestDriveManagement;
    friend class TestMainWindowDeviceEvents;
    friend class TestDriveLifecycleIntegration;

    
    
    void checkSameDiskWarningOnDrop();
    
    
    void updateWarningLabel();

    
    static QPixmap createBulbIcon(int size, const QColor& color);
    
    
    void showDirTreeContextMenu(const QPoint& pos);
    
    
    void refreshDirTree(const QString& path = QString());

    
    void saveDirTreeState();
    void restoreDirTreeState();

    
    void validatePathInputs();
    
    
    void setFieldError(QWidget* widget, bool error);
    
    
    void safelyRemoveDrive(const QString& drivePath);

      
    void safelyRemoveDriveInternal(const QString& drivePath);

      
    bool waitForDriveHandlesReleased(const QString& drive, int timeoutMs = 1000);

      
    bool isDriveStillAccessible(const QString& drive);

      
    void stopTasksOnDrive(const QString& driveRoot);

      
    enum class RemovalResult {
        Success,              
        OtherProgramUsingIt,  
        SystemRemoved         
    };

      
    static RemovalResult determineRemovalResult(bool ejectSuccess, bool driveStillAccessible);

      
    static QString removalResultMessage(RemovalResult result, const QString& driveName);
    
    
    bool isRemovableDrive(const QString& drivePath);

    
    static bool isNetworkDrive(const QString& drivePath);

    
    bool hasActiveTasksOnDrive(const QString& drivePath);

public:
    
    
    static int calcDisplayWidth(const QString& text);

    
    static constexpr int MAX_TASK_NAME_WIDTH = 40;

    void clearAllFieldErrors();
    bool validateCreateInputs();

#ifdef Q_OS_MAC
    
    void onDeviceMountedMac(const QString& devicePath, const DeviceInfo& deviceInfo);
    void onDeviceUnmountedMac(const QString& devicePath);
    void onVolumesDirectoryChanged(const QString& path);
#endif
};

#endif 

