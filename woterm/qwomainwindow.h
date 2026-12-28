/*******************************************************************************************
*
* Copyright (C) 2022 Guangzhou AoYiDuo Network Technology Co.,Ltd. All Rights Reserved.
*
* Contact: http://www.aoyiduo.com
*
*   this file is used under the terms of the Apache License, Version 2.0
* more information follow the website: https://www.apache.org/licenses/LICENSE-2.0.txt
*
*******************************************************************************************/

#pragma once

#include "qwoglobal.h"
#include "qwoquickcommandbar.h"
#include "qwocommanddispatch.h"
#include "qwoupdatepolicy.h"

#include <QMainWindow>
#include <QPointer>
#include <QDockWidget>
#include <QSet>
#include <QColor>
#include <QIcon>

class QMenuBar;
class QMenu;
class QAction;
class QScreen;
class QWindow;
class QVBoxLayout;
class QTabBar;
class QToolBar;
class QWoShower;
class QWoSessionList;
class QWoSftpSidePanel;
class QWoSideDockContainer;
class QWoQuickConnectWidget;
class QScrollArea;
class QWoCommandHistoryForm;
class QToolButton;
class QWoRecentHistory;
class QPushButton;
class QLabel;
class QWoTunnelDialog;
class QWoShowerWidget;
class QWoTermWidget;
class QWoQuickCommandBar;
class QWoUpdateChecker;
class QPushButton;
class QWoCommandInputWidget;
class QSplitter;

namespace Ui {
class QWoMainWindow;
}


class QWoMainWindow : public QMainWindow
{
    Q_OBJECT
public:
    explicit QWoMainWindow(QWidget *parent=nullptr);
    virtual ~QWoMainWindow();
    static QWoMainWindow *instance();
    static QWoShower *shower();

    void updateHistory(const QString& target, int type);
    void refreshLoggingStatus();
    void onActiveTermFocusChanged();
    void showTemporaryStatus(const QString& msg, int durationMs = 3000);
    void applyWindowsAppIcon(bool force = false);
    void reloadQuickCommandBar(bool ensureVisible = false);
    QString resolveSshCurrentPath(const QString &target, int gid) const;
    void handleTerminalNotification(QWoShowerWidget *tabOwner, const QString& title, const QString& body);
    bool isTabNotified(QWoShowerWidget *tabOwner) const;
    void markTabOutputActivity(QWoShowerWidget *tabOwner);
    bool isTabOutputActive(QWoShowerWidget *tabOwner) const;
    void refreshTabVisualState(QWoShowerWidget *tabOwner);
    void refreshTabVisualState(int idx);
    void updateStatusBarInfo();
    void syncSidebarSftpSession();
    void syncQuickCommandBarSession();

protected:
    void closeEvent(QCloseEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void changeEvent(QEvent *event) override;
    bool event(QEvent *event) override;
#ifdef Q_OS_WIN
    bool nativeEvent(const QByteArray &eventType, void *message, long *result) override;
#endif
    bool eventFilter(QObject *obj, QEvent *ev) override;
private slots:
    void onNewSession();
    void onQuickConnect();
    void onQuickConnectWithUri(const QString& uri);
    void onQuickConnectWithProtocol(int openType);
    void onOpenSessionManagerTab();
    void onJavascriptRunner();
    void onOpenRemoteSession();
    void onOpenLocalSession();
    void onOpenLocalShellProfile(const QString& command, const QString& title);
    void onOpenSerialPort(const QString& portName = QString());
    void onLayout();
    void onToggleSftpDock();
    void onEditConfig();    
    void onSessionReadyToConnect(const QString& target, int type);
    void onSessionsReadyToConnect(const QStringList& targets, bool samePage);
    void onActivateSessionTab(const QString& target);
    void onActiveTargetsChanged(const QStringList& targets);
    void onOpenSftpTabRequested(const QString& target, int gid);
    void onActiveSshPathChanged(const QString& target, int gid, const QString& path);
    void onAppStart();
    void onShouldAppExit();
    void onButtonAssistClicked(QToolButton *btn);
    void onQuickConnectAssistClicked(QToolButton *btn);
    void onNewTabMenuAboutToShow();

    void onRecentMenuAboutToShow();

    void onTabMergeButtonClicked();
    void onTabSeperateButtonClicked();    
    void onTabCurrentChanged(int idx);
    void onSwitchToNextTab();
    void onSwitchToPrevTab();
    void onSwitchToTabIndex(int index);
    void onDuplicateCurrentTab();
    void onSessionOptions();
    void onToggleLogSession();
    void onActionCopyAllTriggered();
    void onZoomIn();
    void onZoomOut();
    void onZoomReset();
    void onToggleFullScreen();
    void onChooseTerminalFont();
    void onSendQuickCommand(const QByteArray& payload, bool sendToAllPanes);
    void onSendQuickCommandSequence(const QString& label, const QList<QuickCommandStep>& steps, bool sendToAllPanes);
    void onCancelQuickCommandSequence();
    void onRunNextQuickCommandStep(quint64 token);
    void onToggleQuickCommandBar(bool visible);
    void onToggleCommandInput(bool visible);
    void onSendCommandInput(const QString& text, int targetMode, int *outSentCount = nullptr);
    void onSendCommandRawBytes(const QByteArray& rawBytes, int targetMode, int *outSentCount = nullptr);
    void onSaveCommandInputAsQuickCommand(const QString& command, bool appendEnter, bool parseEscapes);
    void onLockCommandInputTargets(int targetMode, int *outCount);
    void onUnlockCommandInputTargets();

    void onPlaybookButtonClicked();
    void onPlaybookAssistButtonClicked(QToolButton* btn);

    void onTunnelButtonClicked();
    void onTunnelAssistButtonClicked(QToolButton* btn);

private slots:
    void onActionNewTriggered();
    void onActionQuickConnectTriggered();
    void onActionSessionManagerTabTriggered();
    void onActionOpenRemoteTriggered();
    void onActionOpenLocalTriggered();
    void onActionOpenSerialportTriggered();
    void onActionBackupTriggered();
    void onActionRestoreTriggered();
    void onActionMigrateTriggered();
    void onActionExitTriggered();
    void onActionToolbarTriggered();
    void onActionStatusBarTriggered();
    void onActionSessionListTriggered();
    void onActionTTYOptionsTriggered();
    void onActionVNCOptionsTriggered();
    void onActionRDPOptionsTriggered();
    void onActionFtpOptionsTriggered();
    void onActionSystemOptionsTriggered();
    void onActionRestartOptionsTriggered();
    void onActionSettingTriggered();    
    void onActionCheckUpdateTriggered();
    void onActionAboutTriggered();
    void onAutoCheckUpdate();
    void onUpdateBadgeClicked();
    void onUpdateAvailable(const QWoUpdatePolicy::UpdateManifest &manifest);
    void onUpdateAlreadyLatest(const QString &currentVersion, const QString &remoteVersion);
    void onUpdateCheckFailed(const QString &errorMessage);
    void onActionSshKeyManageTriggered();
    void onActionAdminTriggered();
    void onActionPlaybookOptionsTriggered();

    void onFilterArrivedArrived(const QString& name, int type);
    void onFilterCreateArrived(const QString& name);
    void onFilterEditArrived(const QString& name);
    void onFilterQuickConnectArrived(const QString& uri);


    // file
    void onActionStopSessionTriggered();
    void onActionReconnectSessionTriggered();
    void onActionReconnectAllSessionTriggered();
    void onActionLogToFileTriggered();
    void onActionStopLogFileTriggered();
    void onActionStopAllLogFileTriggered();
    void onActionOpenLogFileTriggered();
    void onActionOpenLogDirectoryTriggered();
    // edit
    void onActionCopyTriggered();
    void onActionPasteTriggered();
    void onActionPasteSelectionTextTriggered();
    void onActionSelectAllTriggered();
    void onActionFindTriggered();
    void onActionFindNextTriggered();
    void onActionFindPreviousTriggered();
    void onActionFindAllTriggered();
    void onActionClearScreenTriggered();
    void onActionClearHistoryTriggered();
    void onActionClearAllTriggered();
    void onActionResetWindowSizeTriggered();
    // tab
    void onActionTabCloseTriggered();
    void onActionLeftTabCloseTriggered();
    void onActionRightTabCloseTriggered();
    void onActionOtherTabCloseTriggered();
    void onActionAllTabCloseTriggered();

    // tool
    void onActionTunnelTriggered();

    // window
    void onActionTopAlwayTriggered();
    void onActionTrayModeTriggered();
    void onActionTranslucentTriggered();

    // menu show.
    void onMenuFileAboutToShow();
    void onMenuLogAboutToShow();
    void onMenuEditAboutToShow();
    void onMenuViewAboutToShow();
    void onMenuToolAboutToShow();
    void onMenuTabAboutToShow();
    void onMenuWindowAboutToShow();
    void onMenuHelpAboutToShow();
    void onLanguageMenuAboutToShow();
    void onLanguageActionTriggered(QAction *action);


private:
    void initMenuBar();
    void initUpdateBadge();
    void refreshUpdateBadgeUi();
    void initToolBar();
    void initStatusBar();
    void initTabShortcuts();
    QDockWidget *activeSftpDock() const;
    void applyDockStateForCurrentTab();
    void recordManualDockVisibility(QDockWidget *dock, bool vis);
    void dispatchCommandInput(const QString& text, const QByteArray& rawBytes, bool isRawBytes, int targetMode, int *outSentCount);
    QList<QPointer<QWoTermWidget>> collectCommandInputTargets(int targetMode, bool *outAmbiguous);
    void applyCustomShortcuts();
    void applyGlobalInputPreferences();
    void applyThemeWindowSurface();
    void initFlexibleSidebars();
    void updateSidebarChromeLabels();
    void updateSftpPanelActiveState();
    void saveSidebarLayout();
    void syncOtherSidePanelHints();
    bool sidePanelMeta(const QString& id, QString& title, QString& iconPath) const;
    QWidget *sidePanelWidget(const QString& id);
    void onSidePanelToggleRequested(bool isRight, const QString& id, bool checked);
    void onSidePanelMoveOppositeRequested(bool fromRight, const QString& id);
    void onSwapSidebarsRequested();
    void onSidePanelCurrentChanged(bool isRight, const QString& id);
    void clearTabNotificationBadge(int idx);
    void clearTabOutputActivity(int idx);
    void clearAllTabOutputActivity();
    void ensureTabStatusIcons();
    bool isPointOnTabCloseButton(int idx, const QPoint& pos) const;
    void cancelTabHoverSwitch();
    void focusActiveTabContent();
    void populateBottomQuickMenu(QMenu *menu);
    void populateLocalShellMenu(QMenu *menu);
    void populateEncodingMenu(QMenu *menu);
    void populateFontMenu(QMenu *menu);
    QStringList normalizedStatusBarQuickKeys() const;
    void applyBottomQuickButtonsVisibility();
public:
    void saveLastState();
private:
    void restoreLastState();

    void resetWindowOpacity(bool on, int v);

    bool checkAdminLogin();

    // QWoShowWidget
    QWoShowerWidget *activeShowerWidget();
    QWoTermWidget *activeTermWidget();
    QWoTermWidget *focusTermWidget();
private:
    Ui::QWoMainWindow *ui;
    QPointer<QTabBar> m_tab;
    QIcon m_icoTabConnecting;
    QIcon m_icoTabConnected;
    QIcon m_icoTabPartialDisconnected;
    QIcon m_icoTabDisconnected;
    QPointer<QTimer> m_tabHoverTimer;
    int m_tabHoverPendingIdx;
    int m_tabHoverSwitchDelayMs;
    bool m_tabActivityHighlightEnabled;
    QString m_tabActivityStyle;
    QPointer<QToolButton> m_btnNewTab;
    QPointer<QMenu> m_newTabMenu;
    QPointer<QWoSessionList> m_sessions;
    QPointer<QDockWidget> m_sessionDock;
    struct TabDockState {
        bool hasLeft = false;
        bool leftVisible = true;
        bool hasRight = false;
        bool rightVisible = false;
    };
    QPointer<QWoSftpSidePanel> m_sftpPanel;
    QPointer<QDockWidget> m_sftpDock;
    QHash<QWoShowerWidget*, TabDockState> m_tabDockStates;
    bool m_perTabSidebarState = false;
    bool m_defaultLeftDockVisible = true;
    bool m_defaultRightDockVisible = false;
    bool m_defaultSftpDockVisible = false;
    bool m_applyingTabDockState = false;
    QPointer<QWoSideDockContainer> m_leftSideContainer;
    QPointer<QWoSideDockContainer> m_rightSideContainer;
    QPointer<QScrollArea> m_quickConnectSideHost;
    QPointer<QWoQuickConnectWidget> m_quickConnectSide;
    QPointer<QWoShower> m_shower;
    QPointer<QWoRecentHistory> m_recent;
    QPointer<QPushButton> m_btnTabMerge;
    QPointer<QPushButton> m_btnTabSeparate;
    QPointer<QPushButton> m_btnToolLeftDock;
    QPointer<QPushButton> m_btnToolRightDock;
    QPointer<QAction> m_actToolRightDock;
    QPointer<QWoTunnelDialog> m_dlgTunnel;
    QPointer<QToolButton> m_btnStatusDock;
    QPointer<QToolButton> m_btnStatusSftpDock;
    QPointer<QToolButton> m_btnStatusQuickCmds;
    QPointer<QToolButton> m_btnStatusCmdInput;
    QPointer<QToolButton> m_btnStatusLogging;
    QPointer<QToolButton> m_btnStatusEncoding;
    QPointer<QToolButton> m_btnStatusFont;
    QPointer<QToolButton> m_btnStatusZoom;
    QPointer<QToolButton> m_btnStopQuickSeq;
    QPointer<QToolButton> m_btnStatusQuickConfig;
    QMap<QObject*, QMetaObject::Connection> m_notifiedTabs;
    QMap<QObject*, QMetaObject::Connection> m_activityTabs;
    qint64 m_lastTrayNotifyMs;
    QPointer<QMenu> m_viewQuickButtonsMenu;
    QPointer<QMenu> m_viewEncodingMenu;
    QPointer<QAction> m_actChooseFont;
    QPointer<QMenu> m_menuLanguage;
    QPointer<QMenu> m_menuLocalShells;
    QPointer<QAction> m_actStatusBar;
    QPointer<QAction> m_actQuickCmdBar;
    QPointer<QAction> m_actCmdInput;
    QPointer<QAction> m_actSftpDock;
    QPointer<QAction> m_actLogSession;
    QPointer<QAction> m_actCopyAll;
    QPointer<QAction> m_actDuplicateTab;
    QPointer<QAction> m_actSessionOptions;
    QPointer<QAction> m_actNextTab;
    QPointer<QAction> m_actPrevTab;
    QPointer<QAction> m_actZoomIn;
    QPointer<QAction> m_actZoomOut;
    QPointer<QAction> m_actZoomReset;
    QPointer<QAction> m_actFullScreen;
    QPointer<QSplitter> m_centralSplitter;
    QPointer<QWoCommandInputWidget> m_cmdInputWidget;
    QList<WoCommandDispatch::LockedTarget<QPointer<QWoTermWidget>>> m_cmdInputLockedTargets;
    bool m_cmdInputTargetsLocked = false;
    QPointer<QWoQuickCommandBar> m_quickCmdBar;
    QMap<QString, QList<QPointer<QToolButton>>> m_statusQuickButtons;
    QPointer<QLabel> m_lblStatusTab;
    QPointer<QLabel> m_lblStatusCount;
    QPointer<QPushButton> m_btnUpdateBadge;
    QPointer<QWoUpdateChecker> m_updateChecker;
    QWoUpdatePolicy::UpdateManifest m_pendingUpdateManifest;
    bool m_updateCheckIsManual = false;
    QIcon m_icoUpdateDot;
    struct QuickSeqTask {
        quint64 token;
        QString label;
        QList<QuickCommandStep> steps;
        int index;
        int currentWaitMs;
        QPointer<QWoShowerWidget> owner;
        QList<WoCommandDispatch::LockedTarget<QPointer<QWoTermWidget>>> targets;
    };
    quint64 m_quickSeqToken;
    QMap<quint64, QuickSeqTask> m_activeQuickSeqs;
    void refreshQuickSeqStatusUi();
    void bindScreenChangeSignals();
    void scheduleDisplayRefresh(int delayMs = 0);
    void onDisplayMetricsChanged();
    QPointer<QScreen> m_connectedScreen;
    QPointer<QWindow> m_connectedWindow;
    QPointer<QTimer> m_displayRefreshTimer;
    int m_lastDisplayDpiX;
    int m_lastDisplayDpiY;
    qreal m_lastDisplayDpr;
#ifdef Q_OS_WIN
    void *m_winBgBrush;
    QColor m_winBgBrushColor;
    int m_lastDwmDarkMode;
    void *m_winBigIcon;
    void *m_winSmallIcon;
    QString m_lastWinIconStyle;
#endif
};
