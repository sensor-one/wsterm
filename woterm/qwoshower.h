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

#include <QStackedWidget>
#include <QPointer>
#include <QIcon>
#include <QList>
#include <QMap>
#include <QHash>

class QTabBar;
class QWoTermWidget;
class QWoTermWidgetImpl;
class QWoShowerWidget;
class QWoUsageWidget;
class QMenu;
class QWoFloatWindow;
class QWoSessionManagerTab;
class QWoRecentHistory;

#define TAB_TYPE_NAME ("tabtype")
#define TAB_TARGET_IMPL ("tabimpl")

class QWoShowerWidget;
class QWoShower : public QStackedWidget
{
    Q_OBJECT
private:
    typedef enum {
        ETShell = 0x01,
        ETSsh = 0x02,
        ETScript = 0x03
    } ETabType;

    enum ELimitType {
        ELT_LOCALSHELL = 0,
        ELT_SCRIPTRUNNER = 1,
        ELT_SSH = 2,
        ELT_SFTP = 3,
        ELT_TELNET = 4,
        ELT_RLOGIN = 5,
        ELT_RDP = 6,
        ELT_VNC = 7,
        ELT_WEB = 8,
        ELT_SERIALPORT = 9,
        ELT_PLAYBOOK = 10,
        ELT_SCRIPT,
        ELT_SESSION_MANAGER
    };
public:
    explicit QWoShower(QTabBar *tab, QWidget *parent=nullptr);
    virtual ~QWoShower();
    bool openSessionManagerTab(bool focusQuickConnect = false);
    QWoSessionManagerTab *sessionManagerTab() const;
    void bindRecentHistory(QWoRecentHistory *recent);
    QStringList activeSessionTargets() const;
    bool activateTabByTarget(const QString& target);
    bool openTargetsInDifferentTabs(const QStringList& targets);
    bool openTargetsInSameTab(const QStringList& targets);
    bool openPlayBook(const QString& name, const QString& path);
    bool openLocalShell(const QString& shellCommand = QString(), const QString& tabTitle = QString());
    bool hasDefaultLocalShell() const;

    bool openSsh(const QString& target, int gid = -1);
    bool openSftp(const QString& target, int gid = -1);

    bool openTelnet(const QString& target);

    bool openRLogin(const QString& target);

    bool openMstsc(const QString& target);
    bool openVnc(const QString& target);
    bool openWebBrowser(const QString& url = QString(), const QString& title = QString(), bool fixedTitle = false, bool fromPopup = false);
    bool openWebSession(const QString& target);
    bool openSerialPort(const QString& portName = QString());
    bool openSerialSession(const QString& target);
    void setBackgroundColor(const QColor& clr);

    void closeSession(int idx, bool force);
    void closeTab(int idx);
    void closeOtherTabs(int idx);
    void closeLeftTabs(int idx);
    void closeRightTabs(int idx);
    void closeAllTabs();
    bool duplicateTab(int idx);
    bool duplicateCurrentTab();
    bool duplicateSession(QWoShowerWidget *impl);
    void moveCurrentTabAfter(QWoShowerWidget *anchor);
    QByteArray serializeOpenTabs(int *activeIndex = nullptr) const;
    int restoreOpenTabs(const QByteArray &json, int activeIndex = -1);
    //

    Q_INVOKABLE void mergeFromRightTab();
    Q_INVOKABLE void mergeFromRightTabFor(QWoShowerWidget *targetImpl);
    Q_INVOKABLE void seperateToRightTab();
    Q_INVOKABLE void seperateToRightTabFor(QWoShowerWidget *targetImpl);
    Q_INVOKABLE void seperateSingleTermToTab(QWoTermWidget *term);
    void promoteFirstPane(QWoTermWidgetImpl *source);
    Q_INVOKABLE bool restoreSession(QWoShowerWidget *impl);
    Q_INVOKABLE void floatSession(QWoShowerWidget *impl, bool full);
    void detachAndCloseWidget(QWoShowerWidget *target);

    Q_INVOKABLE static void forceToCloseTopLevelWidget(QWidget *child);

    int tabCount();
signals:
    void tabEmpty();
    void openSessionManage();
    void openQuickConnectRequested();
    void floatChanged(QWoShowerWidget *shower, bool bFloat);
    void activeTargetsChanged(const QStringList& targets);

protected:
    virtual void resizeEvent(QResizeEvent *event);
    void syncGeometry(QWidget *widget);

    void paintEvent(QPaintEvent *event);
    bool eventFilter(QObject *obj, QEvent *ev);
    void mouseDoubleClickEvent(QMouseEvent *event) override;


private:
    void createTab(QWoShowerWidget *widget, const QIcon& icon, const QString& tabName, int idx = -1, bool activate = true);
    bool tabMouseButtonPress(QMouseEvent *ev);
    bool tabMouseButtonMove(QMouseEvent *ev);

private slots:
    void onTabCloseRequested(int index);
    void onTabCurrentChanged(int index);
    void onTabWidgetDestroy(QObject *it);
    void onTabbarDoubleClicked(int index);
    void onCloseThisTabSession();
    void onCloseOtherTabSession();
    void onNewTheSameSession();
    void onOpenSftpForTabSession();
    void onCopyTabSessionAddress();
    void onSessionOptionsForTab();
    void onToggleLogForTab();
    void onEditThisTabSession();
    void onSaveTempTabSession();
    void onFloatThisTabSession();
    void onCleanNilFloatWindow();
    void onTabContextMenu(QMouseEvent *ev);
    void onOpenRemoteSession();
    void onOpenLocalSession();
    void onOpenSerialPortSession(const QString& portName = QString());
    void onOpenQuickConnect();

private:
    void finishSessionSave(QWoShowerWidget *impl, const QString &oldTarget);
    void updateTabTarget(QWoShowerWidget *impl);
    void notifyActiveTargetsChanged();
    void releaseTempHostIfUnused(const QString &target, QWidget *exclude = nullptr);
    bool isTargetReferencedElsewhere(const QString& target, QWidget *exclude = nullptr) const;
    bool openHostByTarget(const QString& target);
    bool attachPaneTab(QWoTermWidget *term, int idx, QWoTermWidgetImpl *source = nullptr);

private:
    QIcon m_manageico;
    QIcon m_bookico;
    QIcon m_jsico;
    QIcon m_ptyico;
    QIcon m_telico;
    QIcon m_sshico;
    QIcon m_ftpico;
    QIcon m_rloico;
    QIcon m_mtsico;
    QIcon m_serico;
    QIcon m_vncico;
    QIcon m_webico;
    QPointer<QTabBar> m_tab;
    QPointer<QMenu> m_tabMenu;
    QFont m_font;
    int m_implCount;

    QList<QPointer<QWoFloatWindow>> m_floats;

    bool m_tabDragAway;
    QPointer<QWoShowerWidget> m_tabDragWidget;
    QPointer<QWoSessionManagerTab> m_sessionManagerTab;
    QObject *m_sessionManagerRaw;
    QHash<QObject*, QString> m_widgetTargets;
    QPointer<QWoRecentHistory> m_recentHistory;
};
