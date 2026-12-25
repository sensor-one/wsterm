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

#include "qwoshower.h"
#include "qwosshtermwidgetimpl.h"
#include "qwotelnettermwidgetimpl.h"
#include "qworlogintermwidgetimpl.h"
#include "qwosftpwidgetimpl.h"
#include "qwoserialwidgetimpl.h"
#include "qwovncwidgetimpl.h"
#ifdef FOSTERM_ENABLE_WEBVIEW2
#include "qwowebbrowserwidget.h"
#endif
#include <QDesktopServices>
#include <QUrl>
#include "qwordpwidgetimpl.h"
#include "qwoptytermwidgetimpl.h"
#include "qwoptytermwidget.h"
#include "qwosshtermwidget.h"
#include "qwotelnettermwidget.h"
#include "qworlogintermwidget.h"
#include "qwomainwindow.h"
#include "qwosshconf.h"
#include "qwoevent.h"
#include "qwosetting.h"
#include "qwoutils.h"
#include "qwosshconf.h"
#include "qwofloatwindow.h"
#include "qkxmessagebox.h"
#include "qwobindportpermissiondialog.h"
#include "qkxver.h"
#include "qwosessionproperty.h"
#include "qwoplaybookwidget.h"
#include "qwoplaybookwidgetimpl.h"
#include "qwosessionmanagertab.h"
#include "qworecenthistory.h"
#include "qwohostlistmodel.h"
#include "qwohosttreemodel.h"

#include <QTabBar>
#include <QResizeEvent>
#include <QMouseEvent>
#include <QtGlobal>
#include <QSplitter>
#include <QDebug>
#include <QPainter>
#include <QApplication>
#include <QIcon>
#include <QMenu>
#include <QProcess>
#include <QVBoxLayout>
#include <QIcon>
#include <QTimer>
#include <QClipboard>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#define FLOAT_WINDOW_TITLE      ("FloatTitle")
#define FLOAT_WINDOW_TOOLBAR    ("FloatToolbar")
#define FLOAT_WINDOW_ICON       ("FloatIcon")

#define TAB_ITEM_DRAG_AWAY_DISTANCE  (100)

QWoShower::QWoShower(QTabBar *tab, QWidget *parent)
    : QStackedWidget (parent)
    , m_tab(tab)
    , m_implCount(0)
    , m_sessionManagerRaw(nullptr)
{
    m_manageico = QIcon("../private/skins/black/manage.png");
    m_jsico = QIcon("../private/skins/black/javascript.png");
    m_bookico = QIcon("../private/skins/black/js.png");
    m_ptyico = QIcon("../private/skins/black/console.png");
    m_sshico = QIcon("../private/skins/black/ssh2.png");
    m_ftpico = QIcon("../private/skins/black/sftp.png");
    m_telico = QIcon("../private/skins/black/telnet.png");
    m_rloico = QIcon("../private/skins/black/rlogin.png");
    m_mtsico = QIcon("../private/skins/black/mstsc2.png");
    m_serico = QIcon("../private/skins/black/serialport.png");
    m_vncico = QIcon("../private/skins/black/vnc2.png");
    m_webico = QIcon("../private/skins/black/link.png");
    QObject::connect(tab, SIGNAL(tabCloseRequested(int)), this, SLOT(onTabCloseRequested(int)));
    QObject::connect(tab, SIGNAL(currentChanged(int)), this, SLOT(onTabCurrentChanged(int)));
    QObject::connect(tab, SIGNAL(tabBarDoubleClicked(int)), this, SLOT(onTabbarDoubleClicked(int)));
    connect(QWoSshConf::instance(), &QWoSshConf::serverRenamed, this,
            [this](const QString &oldName, const QString &newName) {
        // A saved session may also be a secondary pane or live in a floating window.
        bool changed = false;
        for(QObject *widget : m_widgetTargets.keys()) {
            auto *impl = qobject_cast<QWoTermWidgetImpl*>(widget);
            if(!impl) {
                continue;
            }
            if(impl->isRemoteSession() && impl->targetName() == oldName) {
                impl->setTargetName(newName);
                updateTabTarget(impl);
                changed = true;
            }else if(impl->renameRemotePanes(oldName, newName)) {
                changed = true;
            }
        }
        if(changed) {
            notifyActiveTargetsChanged();
        }
    });
    tab->installEventFilter(this);
}

QWoShower::~QWoShower()
{
    for(auto it = m_floats.begin(); it != m_floats.end(); it++) {
        QWoFloatWindow *wfloat = *it;
        if(wfloat != nullptr) {
            wfloat->close();
        }
    }
}

bool QWoShower::openSessionManagerTab(bool focusQuickConnect)
{
    if(m_sessionManagerTab) {
        for(int i = 0; i < m_tab->count(); ++i) {
            QVariant v = m_tab->tabData(i);
            if(v.value<QWoShowerWidget*>() == m_sessionManagerTab.data()) {
                m_tab->setCurrentIndex(i);
                setCurrentWidget(m_sessionManagerTab);
                m_sessionManagerTab->refreshAll();
                if(focusQuickConnect) {
                    m_sessionManagerTab->focusQuickConnect();
                }
                return true;
            }
        }
    }

    QWoSessionManagerTab *mgr = new QWoSessionManagerTab(m_tab, this);
    mgr->setProperty("ETabLimitType", ELT_SESSION_MANAGER);
    mgr->bindRecentHistory(m_recentHistory);
    mgr->setActiveTargets(activeSessionTargets());

    QObject::connect(mgr, &QWoSessionManagerTab::readyToConnect, this, [=](const QString& target, int type) {
        QMetaObject::invokeMethod(QWoMainWindow::instance(), "onSessionReadyToConnect",
                                  Qt::QueuedConnection, Q_ARG(QString, target), Q_ARG(int, type));
    });
    QObject::connect(mgr, &QWoSessionManagerTab::readyToConnectBatch, this, [=](const QStringList& targets, bool samePage) {
        if(samePage) {
            openTargetsInSameTab(targets);
        }else{
            openTargetsInDifferentTabs(targets);
        }
    });
    QObject::connect(mgr, SIGNAL(openLocalShellRequested()), this, SLOT(onOpenLocalSession()));
    QObject::connect(mgr, &QWoSessionManagerTab::openLocalShellWithCommandRequested, this, [=](const QString& cmd, const QString& title) {
        openLocalShell(cmd, title);
    });
    QObject::connect(mgr, SIGNAL(openSerialPortRequested(QString)), this, SLOT(onOpenSerialPortSession(QString)));
    QObject::connect(mgr, &QWoSessionManagerTab::activateSessionTabRequested, this, [=](const QString& target) {
        activateTabByTarget(target);
    });

    m_sessionManagerTab = mgr;
    m_sessionManagerRaw = mgr;
    createTab(mgr, m_manageico, tr("Sessions"), 0);
    if(focusQuickConnect) {
        mgr->focusQuickConnect();
    }
    return true;
}

QWoSessionManagerTab *QWoShower::sessionManagerTab() const
{
    return m_sessionManagerTab;
}

void QWoShower::bindRecentHistory(QWoRecentHistory *recent)
{
    m_recentHistory = recent;
    if(m_sessionManagerTab) {
        m_sessionManagerTab->bindRecentHistory(recent);
    }
}

QStringList QWoShower::activeSessionTargets() const
{
    QStringList list;
    auto collectWidget = [&](QWoShowerWidget *w) {
        if(w == nullptr || w->showerType() == QWoShowerWidget::eSessionManager) {
            return;
        }
        QString t = w->targetName();
        if(!t.isEmpty() && !list.contains(t)) {
            list.append(t);
        }
        if(QWoTermWidgetImpl *impl = qobject_cast<QWoTermWidgetImpl*>(w)) {
            QList<QPointer<QWoTermWidget>> terms = impl->termAll();
            for(int k = 0; k < terms.size(); ++k) {
                QWoTermWidget *tw = terms.at(k);
                if(tw && !tw->target().isEmpty() && !list.contains(tw->target())) {
                    list.append(tw->target());
                }
            }
        }
    };
    for(int i = 0; i < m_tab->count(); ++i) {
        collectWidget(m_tab->tabData(i).value<QWoShowerWidget*>());
    }
    for(int i = 0; i < m_floats.size(); ++i) {
        QWoFloatWindow *wf = m_floats.at(i);
        if(wf != nullptr) {
            collectWidget(wf->childWidget());
        }
    }
    return list;
}

bool QWoShower::activateTabByTarget(const QString &target)
{
    if(target.isEmpty()) {
        return false;
    }
    for(int i = 0; i < m_tab->count(); ++i) {
        QVariant v = m_tab->tabData(i);
        QWoShowerWidget *w = v.value<QWoShowerWidget*>();
        if(w && w->showerType() != QWoShowerWidget::eSessionManager && w->targetName() == target) {
            m_tab->setCurrentIndex(i);
            setCurrentWidget(w);
            return true;
        }
    }
    return false;
}

bool QWoShower::openHostByTarget(const QString &target)
{
    HostInfo hi = QWoSshConf::instance()->find(target);
    if(!hi.isValid()) {
        return false;
    }
    switch(hi.type) {
    case SshWithSftp:
        return openSsh(target);
    case SftpOnly:
        return openSftp(target);
    case Telnet:
        return openTelnet(target);
    case RLogin:
        return openRLogin(target);
    case Mstsc:
        return openMstsc(target);
    case Vnc:
        return openVnc(target);
    case WebBrowser:
        return openWebSession(target);
    case SerialPort:
        return openSerialSession(target);
    default:
        return false;
    }
}

bool QWoShower::openTargetsInDifferentTabs(const QStringList &targets)
{
    bool anyOpened = false;
    for(int i = 0; i < targets.size(); ++i) {
        if(openHostByTarget(targets.at(i))) {
            anyOpened = true;
        }
    }
    return anyOpened;
}

bool QWoShower::openTargetsInSameTab(const QStringList &targets)
{
    if(targets.isEmpty()) {
        return false;
    }
    QList<QPointer<QWoTermWidgetImpl>> termImpls;
    for(int i = 0; i < targets.size(); ++i) {
        const QString &t = targets.at(i);
        HostInfo hi = QWoSshConf::instance()->find(t);
        if(!hi.isValid()) {
            continue;
        }
        bool isTerm = (hi.type == SshWithSftp || hi.type == Telnet || hi.type == RLogin);
        if(!openHostByTarget(t)) {
            break;
        }
        if(isTerm) {
            int curIdx = m_tab->currentIndex();
            if(curIdx >= 0) {
                QWoTermWidgetImpl *impl = m_tab->tabData(curIdx).value<QWoTermWidgetImpl*>();
                if(impl) {
                    termImpls.append(impl);
                }
            }
        }
    }
    if(termImpls.size() > 1) {
        QPointer<QWoShower> that(this);
        QTimer::singleShot(180, this, [=]() {
            if(that == nullptr) {
                return;
            }
            QWoTermWidgetImpl *primary = termImpls.first();
            if(primary == nullptr) {
                return;
            }
            for(int i = 1; i < termImpls.size(); ++i) {
                QWoTermWidgetImpl *other = termImpls.at(i);
                if(other == nullptr || other == primary) {
                    continue;
                }
                QList<QPointer<QWoTermWidget>> terms = other->termAll();
                for(int k = 0; k < terms.size(); ++k) {
                    QWoTermWidget *tw = terms.at(k);
                    if(tw == nullptr) {
                        continue;
                    }
                    tw->detachWidget();
                    primary->attachBy(tw);
                }
                if(other->termCount() == 0) {
                    detachAndCloseWidget(other);
                }
            }
            for(int t = 0; t < m_tab->count(); ++t) {
                if(m_tab->tabData(t).value<QWoShowerWidget*>() == primary) {
                    m_tab->setCurrentIndex(t);
                    setCurrentWidget(primary);
                    break;
                }
            }
        });
    }
    return !targets.isEmpty();
}

bool QWoShower::openPlayBook(const QString& name, const QString &path)
{
    if(m_implCount >= QKxVer::instance()->maxTabCount()) {
        QKxMessageBox::information(this, tr("Version restrictions"), tr("The tab's count has reached the limit."));
        return false;
    }
    QString target = tr("PB")+":"+name;
    QWoPlaybookWidgetImpl *impl = new QWoPlaybookWidgetImpl(path, target, m_tab, this);
    impl->setProperty("ETabLimitType", ELT_PLAYBOOK);
    createTab(impl, m_bookico, target);
    impl->setProperty(FLOAT_WINDOW_TOOLBAR, QWoFloatWindow::ETT_Common);
    impl->setProperty(FLOAT_WINDOW_TITLE, "FOSTerm:"+target);
    impl->setProperty(FLOAT_WINDOW_ICON, ":/woterm/resource/images/black/js.png");
    emit floatChanged(impl, false);
    m_implCount++;
    return true;
}

bool QWoShower::hasDefaultLocalShell() const
{
    for(int i = 0; i < m_tab->count(); ++i) {
        auto *shell = qobject_cast<QWoPtyTermWidgetImpl*>(m_tab->tabData(i).value<QWoShowerWidget*>());
        if(shell && shell->shellCommand().trimmed().isEmpty()) {
            return true;
        }
    }
    return false;
}

bool QWoShower::openLocalShell(const QString &shellCommand, const QString &tabTitle)
{
    if(m_implCount >= QKxVer::instance()->maxTabCount()) {
        QKxMessageBox::information(this, tr("Version restrictions"), tr("The tab's count has reached the limit."));
        return false;
    }
    QString target = tabTitle.trimmed().isEmpty() ? tr("Local shell") : tabTitle.trimmed();
    QWoPtyTermWidgetImpl *impl = new QWoPtyTermWidgetImpl(target, QWoUtils::gid(), m_tab, this, shellCommand);
    impl->setProperty("ETabLimitType", ELT_LOCALSHELL);
    createTab(impl, m_ptyico, target);
    impl->setProperty(FLOAT_WINDOW_TOOLBAR, QWoFloatWindow::ETT_Term);
    impl->setProperty(FLOAT_WINDOW_TITLE, "FOSTerm:"+target);
    impl->setProperty(FLOAT_WINDOW_ICON, ":/woterm/resource/images/console.png");
    emit floatChanged(impl, false);
    m_implCount++;
    return true;
}


bool QWoShower::openSsh(const QString &target, int gid)
{
    if(m_implCount >= QKxVer::instance()->maxTabCount()) {
        QKxMessageBox::information(this, tr("Version restrictions"), tr("The tab's count has reached the limit."));
        return false;
    }
    if(gid < 0) {
        gid = QWoUtils::gid();
    }
    QWoSshTermWidgetImpl *impl = new QWoSshTermWidgetImpl(target, gid, m_tab, this);
    impl->setProperty("ETabLimitType", ELT_SSH);
    createTab(impl, m_sshico, target);
    impl->setProperty(FLOAT_WINDOW_TOOLBAR, QWoFloatWindow::ETT_Term);
    impl->setProperty(FLOAT_WINDOW_TITLE, "FOSTerm:"+target);
    impl->setProperty(FLOAT_WINDOW_ICON, ":/woterm/resource/images/ssh2.png");
    emit floatChanged(impl, false);
    m_implCount++;

    QWoMainWindow::instance()->updateHistory(target, EOT_SSH);
    return true;
}


bool QWoShower::openSftp(const QString &target, int gid)
{
    if(gid < 0) {
        gid = QWoUtils::gid();
    }
    if(m_implCount >= QKxVer::instance()->maxTabCount()) {
        QKxMessageBox::information(this, tr("Version restrictions"), tr("The tab's count has reached the limit."));
        return false;
    }
    QWoSftpWidgetImpl *impl = new QWoSftpWidgetImpl(target, gid, m_tab, this);
    impl->setProperty("ETabLimitType", ELT_SFTP);
    createTab(impl, m_ftpico, target);
    impl->setProperty(FLOAT_WINDOW_TOOLBAR, QWoFloatWindow::ETT_Term);
    impl->setProperty(FLOAT_WINDOW_TITLE, "FOSTerm:"+target);
    impl->setProperty(FLOAT_WINDOW_ICON, ":/woterm/resource/images/sftp.png");
    emit floatChanged(impl, false);
    m_implCount++;

    QWoMainWindow::instance()->updateHistory(target, EOT_SFTP);
    return true;
}

bool QWoShower::openTelnet(const QString &target)
{
    if(m_implCount >= QKxVer::instance()->maxTabCount()) {
        QKxMessageBox::information(this, tr("Version restrictions"), tr("The tab's count has reached the limit."));
        return false;
    }
    QWoTelnetTermWidgetImpl *impl = new QWoTelnetTermWidgetImpl(target, QWoUtils::gid(), m_tab, this);
    impl->setProperty("ETabLimitType", ELT_TELNET);
    createTab(impl, m_telico, target);
    impl->setProperty(FLOAT_WINDOW_TOOLBAR, QWoFloatWindow::ETT_Term);
    impl->setProperty(FLOAT_WINDOW_TITLE, "FOSTerm:"+target);
    impl->setProperty(FLOAT_WINDOW_ICON, ":/woterm/resource/images/telnet.png");
    emit floatChanged(impl, false);
    m_implCount++;

    QWoMainWindow::instance()->updateHistory(target, EOT_TELNET);
    return true;
}


bool QWoShower::openRLogin(const QString &target)
{
    if(m_implCount >= QKxVer::instance()->maxTabCount()) {
        QKxMessageBox::information(this, tr("Version restrictions"), tr("The tab's count has reached the limit."));
        return false;
    }
    if(QWoUtils::hasUnprivilegedPortPermission()) {
        QWoRLoginTermWidgetImpl *impl = new QWoRLoginTermWidgetImpl(target, QWoUtils::gid(), m_tab, this);
        impl->setProperty("ETabLimitType", ELT_RLOGIN);
        createTab(impl, m_rloico, target);
        impl->setProperty(FLOAT_WINDOW_TOOLBAR, QWoFloatWindow::ETT_Term);
        impl->setProperty(FLOAT_WINDOW_TITLE, "FOSTerm:"+target);
        impl->setProperty(FLOAT_WINDOW_ICON, ":/woterm/resource/images/rlogin.png");
        emit floatChanged(impl, false);
        m_implCount++;

        QWoMainWindow::instance()->updateHistory(target, EOT_RLOGIN);
        return true;
    }
    QWoBindPortPermissionDialog dlg(target, this);
    if(dlg.exec() == (QDialog::Accepted+1)) {
        return openRLogin(target);
    }
    return false;
}


bool QWoShower::openMstsc(const QString &target)
{
    if(m_implCount >= QKxVer::instance()->maxTabCount()) {
        QKxMessageBox::information(this, tr("Version restrictions"), tr("The tab's count has reached the limit."));
        return false;
    }
    QWoRdpWidgetImpl *impl = new QWoRdpWidgetImpl(target, m_tab, this);
    impl->setProperty("ETabLimitType", ELT_RDP);
    createTab(impl, m_mtsico, target);
    impl->setProperty(FLOAT_WINDOW_TOOLBAR, QWoFloatWindow::ETT_Mstsc);
    impl->setProperty(FLOAT_WINDOW_TITLE, "FOSTerm:"+target);
    impl->setProperty(FLOAT_WINDOW_ICON, ":/woterm/resource/images/mstsc2.png");
    emit floatChanged(impl, false);
    m_implCount++;

    QWoMainWindow::instance()->updateHistory(target, EOT_MSTSC);
    return true;
}

bool QWoShower::openVnc(const QString &target)
{
    if(m_implCount >= QKxVer::instance()->maxTabCount()) {
        QKxMessageBox::information(this, tr("Version restrictions"), tr("The tab's count has reached the limit."));
        return false;
    }
    QWoVncWidgetImpl *impl = new QWoVncWidgetImpl(target, m_tab, this);
    impl->setProperty("ETabLimitType", ELT_VNC);
    createTab(impl, m_vncico, target);
    impl->setProperty(FLOAT_WINDOW_TOOLBAR, QWoFloatWindow::ETT_Vnc);
    impl->setProperty(FLOAT_WINDOW_TITLE, "FOSTerm:"+target);
    impl->setProperty(FLOAT_WINDOW_ICON, ":/woterm/resource/images/vnc2.png");
    emit floatChanged(impl, false);
    m_implCount++;

    QWoMainWindow::instance()->updateHistory(target, EOT_VNC);
    return true;
}

bool QWoShower::openWebBrowser(const QString &url, const QString &title, bool fixedTitle, bool fromPopup)
{
#ifdef FOSTERM_ENABLE_WEBVIEW2
    if(m_implCount >= QKxVer::instance()->maxTabCount()) {
        QKxMessageBox::information(this, tr("Version restrictions"), tr("The tab's count has reached the limit."));
        return false;
    }
    const QString tabName = title.trimmed().isEmpty()
        ? (url.trimmed().isEmpty() ? tr("Browser") : url.trimmed().left(28))
        : title.trimmed();
    QWoWebBrowserWidget *impl = new QWoWebBrowserWidget(tabName, url, this);
    impl->setProperty("ETabLimitType", ELT_WEB);
    impl->setProperty("webFixedTitle", fixedTitle);
    impl->setOpenedFromPopup(fromPopup);
    createTab(impl, m_webico, tabName);
    QObject::connect(impl, &QWoWebBrowserWidget::tabTitleChanged, this, [this](QWoShowerWidget *w, const QString &newTitle) {
        if(!m_tab || !w || newTitle.isEmpty()) {
            return;
        }
        const bool isFixed = w->property("webFixedTitle").toBool();
        const QString badgePrefix = QString(QChar(0x25CF)) + QLatin1Char(' ');
        for(int i = 0; i < m_tab->count(); ++i) {
            if(m_tab->tabData(i).value<QWoShowerWidget*>() == w) {
                if(!isFixed) {
                    const bool hadBadge = m_tab->tabText(i).startsWith(badgePrefix);
                    m_tab->setTabText(i, hadBadge ? (badgePrefix + newTitle) : newTitle);
                }
                if(QWoWebBrowserWidget *web = qobject_cast<QWoWebBrowserWidget*>(w)) {
                    const QString curUrl = web->currentUrl();
                    m_tab->setTabToolTip(i, curUrl.isEmpty() ? newTitle : QString("%1\n%2").arg(newTitle, curUrl));
                }else{
                    m_tab->setTabToolTip(i, newTitle);
                }
                break;
            }
        }
    });
    QObject::connect(impl, &QWoWebBrowserWidget::pageActivityDetected, this, [](QWoShowerWidget *w) {
        if(QWoMainWindow *mw = QWoMainWindow::instance()) {
            mw->markTabOutputActivity(w);
        }
    });
    QObject::connect(impl, &QWoWebBrowserWidget::webNotificationRequested, this, [](QWoShowerWidget *w, const QString &nTitle, const QString &nBody) {
        if(QWoMainWindow *mw = QWoMainWindow::instance()) {
            mw->markTabOutputActivity(w);
            mw->handleTerminalNotification(w, nTitle, nBody);
        }
    });
    QObject::connect(impl, &QWoWebBrowserWidget::openNewTabRequested, this, [this](const QString &newUrl) {
        openWebBrowser(newUrl, QString(), false, true);
    });
    QObject::connect(impl, &QWoWebBrowserWidget::closeTabRequested, this, [this](QWoShowerWidget *w) {
        if(!m_tab || !w) {
            return;
        }
        for(int i = 0; i < m_tab->count(); ++i) {
            if(m_tab->tabData(i).value<QWoShowerWidget*>() == w) {
                closeSession(i, true);
                break;
            }
        }
    });
    m_implCount++;
    return true;
#else
    Q_UNUSED(title);
    Q_UNUSED(fixedTitle);
    Q_UNUSED(fromPopup);
    if(!url.trimmed().isEmpty()) {
        QDesktopServices::openUrl(QUrl(url.trimmed(), QUrl::TolerantMode));
        return true;
    }
    return false;
#endif
}

bool QWoShower::openWebSession(const QString &target)
{
    HostInfo hi = QWoSshConf::instance()->find(target);
    if(!hi.isValid()) {
        return false;
    }
    const QString url = hi.host.trimmed();
    const bool isSaved = !QWoSshConf::instance()->isTempHost(target);
    const bool ok = openWebBrowser(url, hi.name, isSaved);
    if(ok) {
        QWoMainWindow::instance()->updateHistory(target, EOT_WEB);
    }
    return ok;
}

bool QWoShower::openSerialPort(const QString &portName)
{
    if(m_implCount >= QKxVer::instance()->maxTabCount()) {
        QKxMessageBox::information(this, tr("Version restrictions"), tr("The tab's count has reached the limit."));
        return false;
    }
    QString target = portName.isEmpty() ? tr("SerialPort") : portName;
    QWoSerialWidgetImpl *impl = new QWoSerialWidgetImpl(target, QWoUtils::gid(), m_tab, this);
    if(!portName.isEmpty()) {
        impl->selectSerialPort(portName);
    }
    impl->setProperty("ETabLimitType", ELT_SERIALPORT);
    createTab(impl, m_serico, target);
    impl->setProperty(FLOAT_WINDOW_TOOLBAR, QWoFloatWindow::ETT_Term);
    impl->setProperty(FLOAT_WINDOW_TITLE, "FOSTerm:"+target);
    impl->setProperty(FLOAT_WINDOW_ICON, ":/woterm/resource/images/serialport.png");
    emit floatChanged(impl, false);
    m_implCount++;
    return true;
}

bool QWoShower::openSerialSession(const QString &target)
{
    HostInfo hi = QWoSshConf::instance()->find(target);
    if(!hi.isValid() || hi.type != SerialPort) {
        return openSerialPort(target);
    }
    if(m_implCount >= QKxVer::instance()->maxTabCount()) {
        QKxMessageBox::information(this, tr("Version restrictions"), tr("The tab's count has reached the limit."));
        return false;
    }
    const QString tabTitle = !hi.name.isEmpty() ? hi.name : (!hi.host.isEmpty() ? hi.host : tr("SerialPort"));
    QWoSerialWidgetImpl *impl = new QWoSerialWidgetImpl(tabTitle, QWoUtils::gid(), m_tab, this);
    impl->applySerialSession(hi);
    impl->setProperty("ETabLimitType", ELT_SERIALPORT);
    createTab(impl, m_serico, tabTitle);
    impl->setProperty(FLOAT_WINDOW_TOOLBAR, QWoFloatWindow::ETT_Term);
    impl->setProperty(FLOAT_WINDOW_TITLE, "FOSTerm:" + tabTitle);
    impl->setProperty(FLOAT_WINDOW_ICON, ":/woterm/resource/images/serialport.png");
    emit floatChanged(impl, false);
    m_implCount++;
    return true;
}

static bool implMatchesPrimaryPane(const QWoTermWidgetImpl *impl, const QWoTermWidget *pane)
{
    if(!impl || !pane || impl->gid() != pane->gid()) {
        return false;
    }
    if(auto *pty = qobject_cast<const QWoPtyTermWidget*>(pane)) {
        auto *ptyImpl = qobject_cast<const QWoPtyTermWidgetImpl*>(impl);
        return ptyImpl && ptyImpl->shellCommand() == pty->shellCommand();
    }
    if(qobject_cast<const QWoSshTermWidget*>(pane)) {
        return qobject_cast<const QWoSshTermWidgetImpl*>(impl) != nullptr;
    }
    if(qobject_cast<const QWoTelnetTermWidget*>(pane)) {
        return qobject_cast<const QWoTelnetTermWidgetImpl*>(impl) != nullptr;
    }
    if(qobject_cast<const QWoRLoginTermWidget*>(pane)) {
        return qobject_cast<const QWoRLoginTermWidgetImpl*>(impl) != nullptr;
    }
    return false;
}

bool QWoShower::restoreSession(QWoShowerWidget *impl)
{
    impl->setParent(this);
    QString target = impl->targetName();
    QString icon = impl->property(FLOAT_WINDOW_ICON).toString();
    createTab(impl, QIcon(icon), target);
    emit floatChanged(impl, false);

    if(auto *termImpl = qobject_cast<QWoTermWidgetImpl*>(impl)) {
        if(QWoTermWidget *primary = termImpl->termAll().value(0)) {
            if(termImpl->property("needsPrimaryPanePromotion").toBool()
               || !implMatchesPrimaryPane(termImpl, primary)) {
                promoteFirstPane(termImpl);
            }
        }
    }

    QTimer::singleShot(1000, this, SLOT(onCleanNilFloatWindow()));
    return true;
}


void QWoShower::setBackgroundColor(const QColor &clr)
{
    QPalette pal;
    pal.setColor(QPalette::Background, clr);
    pal.setColor(QPalette::Window, clr);
    setPalette(pal);
}

void QWoShower::mergeFromRightTab()
{
    int idx = m_tab->currentIndex();
    if(idx < 0 || idx >= m_tab->count()) {
        return;
    }
    QWoShowerWidget *w = m_tab->tabData(idx).value<QWoShowerWidget*>();
    mergeFromRightTabFor(w);
}

void QWoShower::mergeFromRightTabFor(QWoShowerWidget *targetImpl)
{
    if(targetImpl == nullptr) {
        return;
    }
    int idx = -1;
    for(int i = 0; i < m_tab->count(); ++i) {
        if(m_tab->tabData(i).value<QWoShowerWidget*>() == targetImpl) {
            idx = i;
            break;
        }
    }
    if(idx < 0 || idx >= m_tab->count()) {
        return;
    }
    if(idx == m_tab->count() - 1) {
        QKxMessageBox::information(this, tr("Merge information"), tr("There are no right tab to merge."));
        return;
    }

    QWoTermWidgetImpl *impl = qobject_cast<QWoTermWidgetImpl*>(targetImpl);
    if(impl == nullptr) {
        QKxMessageBox::information(this, tr("Merge information"), tr("Current tab is not a text terminal tab."));
        return;
    }

    QWoShowerWidget *rightWidget = m_tab->tabData(idx + 1).value<QWoShowerWidget*>();
    QWoTermWidgetImpl *implRight = qobject_cast<QWoTermWidgetImpl*>(rightWidget);
    if(implRight == nullptr || implRight == impl) {
        QKxMessageBox::information(this, tr("Merge information"), tr("Cannot merge because the right tab is not a text terminal."));
        return;
    }

    QList<QPointer<QWoTermWidget>> terms = implRight->termAll();
    if(terms.isEmpty()) {
        detachAndCloseWidget(implRight);
        return;
    }
    if(impl->termCount() + terms.length() > 8) {
        QKxMessageBox::information(this, tr("Merge information"), tr("The number of merging has exceeded 8 and cannot be continued."));
        return;
    }

    // Ensure the target tab is active and laid out before attaching split panes
    m_tab->setCurrentIndex(idx);
    setCurrentWidget(impl);

    for(auto it = terms.begin(); it != terms.end(); it++) {
        QWoTermWidget *term = *it;
        if(term == nullptr) {
            continue;
        }
        term->detachWidget();
        impl->attachBy(term);
    }

    if(implRight->termCount() == 0) {
        detachAndCloseWidget(implRight);
    }

    // Re-locate impl in m_tab after removing implRight
    for(int i = 0; i < m_tab->count(); ++i) {
        if(m_tab->tabData(i).value<QWoShowerWidget*>() == impl) {
            m_tab->setCurrentIndex(i);
            setCurrentWidget(impl);
            break;
        }
    }
    if(QWoMainWindow *mw = QWoMainWindow::instance()) {
        mw->refreshTabVisualState(impl);
        mw->syncSidebarSftpSession();
        mw->updateStatusBarInfo();
    }
}

bool QWoShower::attachPaneTab(QWoTermWidget *term, int idx, QWoTermWidgetImpl *source)
{
    if(!term) {
        return false;
    }
    const QString target = term->target();
    const int gid = term->gid();
    QWoTermWidgetImpl *impl = nullptr;
    QIcon icon;
    QString floatIcon;
    ELimitType type;
    if(auto *pty = qobject_cast<QWoPtyTermWidget*>(term)) {
        impl = new QWoPtyTermWidgetImpl(target, gid, m_tab, this, pty->shellCommand());
        type = ELT_LOCALSHELL;
        icon = m_ptyico;
        floatIcon = QStringLiteral(":/woterm/resource/images/console.png");
    }else if(qobject_cast<QWoSshTermWidget*>(term)) {
        impl = new QWoSshTermWidgetImpl(target, gid, m_tab, this);
        type = ELT_SSH;
        icon = m_sshico;
        floatIcon = QStringLiteral(":/woterm/resource/images/ssh2.png");
    }else if(qobject_cast<QWoTelnetTermWidget*>(term)) {
        impl = new QWoTelnetTermWidgetImpl(target, gid, m_tab, this);
        type = ELT_TELNET;
        icon = m_telico;
        floatIcon = QStringLiteral(":/woterm/resource/images/telnet.png");
    }else if(qobject_cast<QWoRLoginTermWidget*>(term)) {
        impl = new QWoRLoginTermWidgetImpl(target, gid, m_tab, this);
        type = ELT_RLOGIN;
        icon = m_rloico;
        floatIcon = QStringLiteral(":/woterm/resource/images/rlogin.png");
    }else{
        return false;
    }

    const QPointer<QWoShowerWidget> prevActive = (m_tab && m_tab->currentIndex() >= 0)
        ? m_tab->tabData(m_tab->currentIndex()).value<QWoShowerWidget*>()
        : nullptr;
    const bool activateTab = (!source || prevActive == source);

    impl->setProperty("ETabLimitType", type);
    if(source) {
        impl->adoptPanesFrom(source);
    }else{
        term->detachWidget();
        impl->setForCreated(term);
    }
    createTab(impl, icon, target, idx, activateTab);
    impl->setProperty(FLOAT_WINDOW_TOOLBAR, QWoFloatWindow::ETT_Term);
    impl->setProperty(FLOAT_WINDOW_TITLE, "FOSTerm:" + target);
    impl->setProperty(FLOAT_WINDOW_ICON, floatIcon);
    emit floatChanged(impl, false);
    ++m_implCount;
    if(source) {
        if(!activateTab && m_tab) {
            QSignalBlocker blocker(m_tab);
            detachAndCloseWidget(source);
        }else{
            detachAndCloseWidget(source);
        }
        impl->resetTabText();
        if(!activateTab && prevActive) {
            setCurrentWidget(prevActive);
        }
        if(auto *mw = QWoMainWindow::instance()) {
            mw->refreshTabVisualState(impl);
            if(activateTab) {
                mw->syncSidebarSftpSession();
                mw->updateStatusBarInfo();
            }
        }
    }
    return true;
}

void QWoShower::promoteFirstPane(QWoTermWidgetImpl *source)
{
    // Use the new primary pane's protocol, connection ID and shell profile.
    if(!source || source->termCount() == 0) {
        return;
    }
    for(int i = 0; i < m_tab->count(); ++i) {
        if(m_tab->tabData(i).value<QWoShowerWidget*>() == source) {
            attachPaneTab(source->termAll().value(0), i, source);
            return;
        }
    }
}

void QWoShower::seperateToRightTab()
{
    int idx = m_tab->currentIndex();
    if(idx < 0 || idx >= m_tab->count()) {
        return;
    }
    QWoShowerWidget *w = m_tab->tabData(idx).value<QWoShowerWidget*>();
    seperateToRightTabFor(w);
}

void QWoShower::seperateToRightTabFor(QWoShowerWidget *targetImpl)
{
    if(targetImpl == nullptr) {
        return;
    }
    int idx = -1;
    for(int i = 0; i < m_tab->count(); ++i) {
        if(m_tab->tabData(i).value<QWoShowerWidget*>() == targetImpl) {
            idx = i;
            break;
        }
    }
    if(idx < 0 || idx >= m_tab->count()) {
        return;
    }

    QWoTermWidgetImpl *impl = qobject_cast<QWoTermWidgetImpl*>(targetImpl);
    if(impl == nullptr) {
        QKxMessageBox::information(this, tr("Seperation information"), tr("Current tab is not a text terminal tab."));
        return;
    }
    QList<QPointer<QWoTermWidget>> rawAll = impl->termAll();
    QList<QPointer<QWoTermWidget>> all;
    for(int i = 0; i < rawAll.size(); ++i) {
        if(rawAll.at(i) != nullptr) {
            all.append(rawAll.at(i));
        }
    }
    if(all.length() <= 1) {
        QKxMessageBox::information(this, tr("Seperation information"), tr("Current tab has only one window, not need to seperate."));
        return;
    }
    int tabTotal = all.length() + m_tab->count() - 1;
    if(tabTotal >= QKxVer::instance()->maxTabCount()) {
        QKxMessageBox::information(this, tr("Version restrictions"), tr("The remaining number of tabs is not enough to seperate."));
        return;
    }

    // Keep the tab's primary pane (all.at(0)) in impl so the surviving tab
    // matches its protocol/connection ownership; promote if mismatched.
    QPointer<QWoTermWidget> keptTerm = all.takeFirst();

    for(int i = all.length() - 1; i >= 0; i--) {
        QWoTermWidget *term = all.at(i);
        attachPaneTab(term, idx + 1);
    }

    if(impl->termCount() == 0) {
        detachAndCloseWidget(impl);
    }else{
        if(keptTerm != nullptr && !implMatchesPrimaryPane(impl, keptTerm)) {
            promoteFirstPane(impl);
            impl = qobject_cast<QWoTermWidgetImpl*>(m_tab->tabData(idx).value<QWoShowerWidget*>());
        }
        if(impl != nullptr) {
            if(keptTerm != nullptr) {
                keptTerm->show();
                keptTerm->setUpdatesEnabled(true);
                impl->setLastFocusWidget(keptTerm);
            }
            for(int i = 0; i < m_tab->count(); ++i) {
                if(m_tab->tabData(i).value<QWoShowerWidget*>() == impl) {
                    m_tab->setCurrentIndex(i);
                    setCurrentWidget(impl);
                    break;
                }
            }
            if(keptTerm != nullptr) {
                keptTerm->setFocus();
            }
        }
    }
    if(QWoMainWindow *mw = QWoMainWindow::instance()) {
        mw->refreshTabVisualState(impl);
        mw->syncSidebarSftpSession();
        mw->updateStatusBarInfo();
    }
}

void QWoShower::seperateSingleTermToTab(QWoTermWidget *term)
{
    if(term == nullptr) {
        return;
    }
    QWoTermWidgetImpl *impl = qobject_cast<QWoTermWidgetImpl*>(term->implementWidget());
    if(impl == nullptr) {
        return;
    }
    if(impl->termCount() <= 1) {
        QKxMessageBox::information(this, tr("Seperation information"), tr("Current tab has only one window, not need to seperate."));
        return;
    }
    if(m_tab->count() + 1 >= QKxVer::instance()->maxTabCount()) {
        QKxMessageBox::information(this, tr("Version restrictions"), tr("The remaining number of tabs is not enough to seperate."));
        return;
    }
    int idx = -1;
    for(int i = 0; i < m_tab->count(); ++i) {
        if(m_tab->tabData(i).value<QWoShowerWidget*>() == impl) {
            idx = i;
            break;
        }
    }
    if(idx < 0) {
        return;
    }

    const bool primary = impl->termAll().value(0) == term;
    if(!attachPaneTab(term, idx + 1)) {
        return;
    }
    if(primary && impl->termCount() > 0) {
        promoteFirstPane(impl);
        impl = qobject_cast<QWoTermWidgetImpl*>(m_tab->tabData(idx).value<QWoShowerWidget*>());
    }

    // Focus the newly separated tab so the user immediately sees the restored pane.
    if(QWoShowerWidget *newImpl = term->implementWidget()) {
        for(int i = 0; i < m_tab->count(); ++i) {
            if(m_tab->tabData(i).value<QWoShowerWidget*>() == newImpl) {
                m_tab->setCurrentIndex(i);
                setCurrentWidget(newImpl);
                break;
            }
        }
        term->show();
        term->setFocus();
    }
    if(impl->termCount() == 0) {
        detachAndCloseWidget(impl);
    }else{
        const QList<QPointer<QWoTermWidget>> rem = impl->termAll();
        if(!rem.isEmpty() && rem.first() != nullptr) {
            rem.first()->show();
            rem.first()->setUpdatesEnabled(true);
        }
    }
    if(QWoMainWindow *mw = QWoMainWindow::instance()) {
        mw->refreshTabVisualState(impl);
        mw->syncSidebarSftpSession();
        mw->updateStatusBarInfo();
    }
}

int QWoShower::tabCount()
{
    return m_tab->count();
}

void QWoShower::resizeEvent(QResizeEvent *event)
{
    QSize newSize = event->size();
    QRect rt(0, 0, newSize.width(), newSize.height());
}

void QWoShower::syncGeometry(QWidget *widget)
{
    QRect rt = geometry();
    rt.moveTo(0, 0);
    widget->setGeometry(rt);
}

void QWoShower::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);
    QRect rt(0, 0, width(), height());
    p.fillRect(rt, QColor(30, 30, 30));

    // Subtle WindTerm-style empty canvas branding & keyboard shortcut hints
    int cy = height() / 2;
    QFont titleFont = p.font();
    titleFont.setPixelSize(34);
    titleFont.setBold(true);
    p.setFont(titleFont);
    p.setPen(QColor(82, 86, 94));
    p.drawText(QRect(0, cy - 86, width(), 44), Qt::AlignCenter, QStringLiteral("FOSTerm"));

    QFont subFont = p.font();
    subFont.setPixelSize(13);
    subFont.setBold(false);
    p.setFont(subFont);
    p.setPen(QColor(125, 130, 140));
    p.drawText(QRect(0, cy - 34, width(), 24), Qt::AlignCenter,
               tr("Alt+S  Session Manager    •    Alt+Q  Quick Connect    •    Double-Click  Open Sessions"));

    QFont tipFont = p.font();
    tipFont.setPixelSize(12);
    p.setFont(tipFont);
    p.setPen(QColor(92, 97, 106));
    p.drawText(QRect(0, cy + 4, width(), 22), Qt::AlignCenter,
               tr("Tip: Use the '+' button on the tab bar or the left Session Manager panel to connect."));
}

void QWoShower::mouseDoubleClickEvent(QMouseEvent *event)
{
    if(m_tab->count() == 0 && event->button() == Qt::LeftButton) {
        openSessionManagerTab(false);
        event->accept();
        return;
    }
    QStackedWidget::mouseDoubleClickEvent(event);
}

bool QWoShower::eventFilter(QObject *obj, QEvent *ev)
{
    QEvent::Type type = ev->type();
    if(type == QEvent::MouseButtonPress) {
        QTabBar* tab = qobject_cast<QTabBar*>(obj);
        if(tab) {
            return tabMouseButtonPress(reinterpret_cast<QMouseEvent*>(ev));
        }
    }else if(type == QEvent::MouseMove) {
        QTabBar* tab = qobject_cast<QTabBar*>(obj);
        if(tab) {
            return tabMouseButtonMove(reinterpret_cast<QMouseEvent*>(ev));
        }
    }
    return false;
}

void QWoShower::detachAndCloseWidget(QWoShowerWidget *target)
{
    if(target == nullptr) {
        return;
    }
    QObject *rawObj = static_cast<QObject*>(target);
    bool wasTracked = m_widgetTargets.contains(rawObj);
    QString targetName = m_widgetTargets.take(rawObj);
    bool isSessionMgr = (rawObj == m_sessionManagerRaw || target == m_sessionManagerTab.data());
    if(isSessionMgr) {
        m_sessionManagerTab = nullptr;
        m_sessionManagerRaw = nullptr;
    }else if(wasTracked && m_implCount > 0) {
        m_implCount--;
    }

    for(int i = 0; i < m_tab->count(); ++i) {
        QVariant v = m_tab->tabData(i);
        if(v.value<QWoShowerWidget*>() == target) {
            removeWidget(target);
            m_tab->removeTab(i);
            break;
        }
    }

    releaseTempHostIfUnused(targetName, target);
    if(auto *impl = qobject_cast<QWoTermWidgetImpl*>(target)) {
        for(const auto &pane : impl->termAll()) {
            if(pane && pane->termType() == QWoTermWidget::ETTRemoteTarget && pane->target() != targetName) {
                releaseTempHostIfUnused(pane->target(), target);
            }
        }
    }

    target->hide();
    target->deleteLater();
    notifyActiveTargetsChanged();
}

void QWoShower::closeSession(int idx, bool force)
{
    if(idx < 0 || idx >= m_tab->count()) {
        return;
    }
    QVariant v = m_tab->tabData(idx);
    QPointer<QWoShowerWidget> target = v.value<QWoShowerWidget*>();
    if(target.isNull()) {
        return;
    }
    if(target->showerType() == QWoShowerWidget::eSessionManager) {
        force = true;
    }
    if(!force) {
        QMap<QString, QString> wmsg = target->collectUnsafeCloseMessage();
        QString msg = tr("Close Or Not");
        if(!wmsg.isEmpty()) {
            msg.append(tr("The follow event will be stop before close this session."));
            msg.append("\r\n");
            for(QMap<QString, QString>::iterator iter = wmsg.begin(); iter != wmsg.end(); iter++) {
                msg.append(QString("%1: %2").arg(iter.key()).arg(iter.value()));
            }
            msg.append("\r\n");
            msg.append(tr("Continue To Close It?"));
        }
        QMessageBox::StandardButton btn = QKxMessageBox::warning(this, tr("CloseSession"), msg, QMessageBox::Ok|QMessageBox::No);
        if(btn == QMessageBox::No || target.isNull()) {
            return ;
        }
    }
    detachAndCloseWidget(target.data());
}

void QWoShower::closeTab(int idx)
{
    closeSession(idx, false);
}

void QWoShower::closeOtherTabs(int idx)
{
    if(idx < 0 || idx >= m_tab->count()) {
        return;
    }
    QList<QWoShowerWidget*> targets;
    for(int i = 0; i < m_tab->count(); i++) {
        if(idx == i) {
            continue;
        }
        QVariant v = m_tab->tabData(i);
        QWoShowerWidget *target = v.value<QWoShowerWidget*>();
        if(target != nullptr) {
            targets.append(target);
        }
    }
    for(int i = 0; i < targets.size(); ++i) {
        detachAndCloseWidget(targets.at(i));
    }
}

void QWoShower::closeLeftTabs(int idx)
{
    if(idx < 0 || idx >= m_tab->count()) {
        return;
    }
    QList<QWoShowerWidget*> targets;
    for(int i = 0; i < idx; i++) {
        QVariant v = m_tab->tabData(i);
        QWoShowerWidget *target = v.value<QWoShowerWidget*>();
        if(target != nullptr) {
            targets.append(target);
        }
    }
    for(int i = 0; i < targets.size(); ++i) {
        detachAndCloseWidget(targets.at(i));
    }
}

void QWoShower::closeRightTabs(int idx)
{
    if(idx < 0 || idx >= m_tab->count()) {
        return;
    }
    QList<QWoShowerWidget*> targets;
    for(int i = idx+1; i < m_tab->count(); i++) {
        QVariant v = m_tab->tabData(i);
        QWoShowerWidget *target = v.value<QWoShowerWidget*>();
        if(target != nullptr) {
            targets.append(target);
        }
    }
    for(int i = 0; i < targets.size(); ++i) {
        detachAndCloseWidget(targets.at(i));
    }
}

void QWoShower::closeAllTabs()
{
    QList<QWoShowerWidget*> targets;
    for(int i = 0; i < m_tab->count(); i++) {
        QVariant v = m_tab->tabData(i);
        QWoShowerWidget *target = v.value<QWoShowerWidget*>();
        if(target != nullptr) {
            targets.append(target);
        }
    }
    for(int i = 0; i < targets.size(); ++i) {
        detachAndCloseWidget(targets.at(i));
    }
}

void QWoShower::createTab(QWoShowerWidget *impl, const QIcon&icon, const QString& tabName, int pos, bool activate)
{
    addWidget(impl);
    m_widgetTargets.insert(impl, impl->targetName());
    int idx = -1;
    if(!activate && m_tab) {
        QSignalBlocker blocker(m_tab);
        idx = m_tab->insertTab(pos, icon, tabName);
        m_tab->setTabData(idx, QVariant::fromValue(impl));
    }else{
        idx = m_tab->insertTab(pos, icon, tabName);
        m_tab->setTabData(idx, QVariant::fromValue(impl));
        m_tab->setCurrentIndex(idx);
    }
    if(QWoMainWindow *mw = QWoMainWindow::instance()) {
        mw->refreshTabVisualState(impl);
    }
    if(auto *term = qobject_cast<QWoTermWidgetImpl*>(impl)) {
        connect(term, &QWoTermWidgetImpl::remotePaneClosed, this, [this](const QString &name) {
            releaseTempHostIfUnused(name);
        });
    }
    QObject::connect(impl, SIGNAL(destroyed(QObject*)), this, SLOT(onTabWidgetDestroy(QObject*)), Qt::UniqueConnection);
    if(activate) {
        setCurrentWidget(impl);
    }
    notifyActiveTargetsChanged();
    qDebug() << "tabCount" << m_tab->count() << ",implCount" << count();
}

bool QWoShower::tabMouseButtonPress(QMouseEvent *ev)
{
    m_tabDragAway = false;
    m_tabDragWidget = nullptr;
    QPoint pt = ev->pos();
    int idx = m_tab->tabAt(pt);
    if(idx < 0) {
        onTabContextMenu(ev);
        return false;
    }
    qDebug() << "tab hit" << idx;
    QVariant v = m_tab->tabData(idx);
    QWoShowerWidget *impl = v.value<QWoShowerWidget*>();
    if(ev->buttons().testFlag(Qt::RightButton)) {
        QMenu menu;
        connect(impl, &QObject::destroyed, &menu, &QMenu::close);
        m_tabMenu = &menu;
        m_tabMenu->setProperty(TAB_TARGET_IMPL, QVariant::fromValue(impl));
        if(impl->showerType() != QWoShowerWidget::eSessionManager) {
            menu.addAction(QIcon("../private/skins/black/copy.png"), tr("Duplicate Tab (Ctrl+Shift+D)"), this, SLOT(onNewTheSameSession()));
            ELimitType limitType = static_cast<ELimitType>(impl->property("ETabLimitType").toInt());
            if(limitType == ELT_SSH) {
                menu.addAction(QIcon("../private/skins/black/sftp.png"), tr("Open SFTP Tab"), this, SLOT(onOpenSftpForTabSession()));
            }
            menu.addSeparator();
        }
        menu.addAction(tr("Close this tab (Ctrl+Shift+W)"), this, SLOT(onCloseThisTabSession()));
        menu.addAction(tr("Close other tab"), this, SLOT(onCloseOtherTabSession()));
        if(impl->showerType() != QWoShowerWidget::eSessionManager) {
            menu.addSeparator();
            if(impl->isRemoteSession()) {
                menu.addAction(tr("Copy host address"), this, SLOT(onCopyTabSessionAddress()));
                if(QWoSshConf::instance()->isTempHost(impl->targetName())) {
                    menu.addAction(QIcon("../private/skins/black/save.png"), tr("Save as Session..."), this, SLOT(onSaveTempTabSession()));
                }
            }
            menu.addAction(QIcon("../private/skins/black/setting.png"), tr("Session Options... (Alt+O)"), this, SLOT(onSessionOptionsForTab()));
            if(qobject_cast<QWoTermWidgetImpl*>(impl) != nullptr) {
                QWoShowerWidget::EHistoryFileState logState = impl->historyFileState();
                bool isLogging = (logState == QWoShowerWidget::eOtherNoFile || logState == QWoShowerWidget::eAllHasFiles);
                menu.addAction(isLogging ? tr("Stop Logging") : tr("Start Logging (From Now)..."), this, SLOT(onToggleLogForTab()));
            }
            menu.addAction(tr("Edit this session"), this, SLOT(onEditThisTabSession()));
            menu.addAction(tr("Float this tab"), this, SLOT(onFloatThisTabSession()));
            menu.addAction(tr("Show full screen"), impl, SLOT(onShowFullScreen()));
            impl->handleTabContextMenu(&menu);
        }
        menu.exec(QCursor::pos());
    }else if(ev->buttons().testFlag(Qt::LeftButton)){
        if(impl->showerType() != QWoShowerWidget::eSessionManager) {
            m_tabDragWidget = impl;
        }
    }
    return false;
}

bool QWoShower::tabMouseButtonMove(QMouseEvent *ev)
{
    QPoint pt = ev->pos();
    if(ev->buttons().testFlag(Qt::LeftButton)) {
        if(pt.y() > TAB_ITEM_DRAG_AWAY_DISTANCE) {
            //qDebug() << "tabMouseButtonMove" << pt;
            if(m_tabDragWidget) {
                floatSession(m_tabDragWidget, false);
                m_tabDragWidget = nullptr;
            }
        }
    }
    return false;
}

void QWoShower::onTabCloseRequested(int idx)
{
    closeSession(idx, false);
}

void QWoShower::onTabCurrentChanged(int idx)
{
    if(idx < 0) {
        return;
    }
    QVariant v = m_tab->tabData(idx);
    if(v.isValid()) {
        QWoShowerWidget *impl = v.value<QWoShowerWidget *>();
        setCurrentWidget(impl);
    }
}

void QWoShower::onTabWidgetDestroy(QObject *it)
{
    QWidget *target = static_cast<QWidget*>(it);
    bool wasTracked = m_widgetTargets.contains(it);
    QString destroyedTargetName = m_widgetTargets.take(it);
    bool isSessionMgr = (it == m_sessionManagerRaw || it == static_cast<QObject*>(m_sessionManagerTab.data()));
    if(isSessionMgr) {
        m_sessionManagerTab = nullptr;
        m_sessionManagerRaw = nullptr;
    }else if(wasTracked && m_implCount > 0) {
        m_implCount--;
    }
    for(int i = 0; i < m_tab->count(); i++) {
        QVariant v = m_tab->tabData(i);
        QWoShowerWidget *impl = v.value<QWoShowerWidget *>();
        if(static_cast<QObject*>(impl) == it) {
            removeWidget(target);
            m_tab->removeTab(i);
            break;
        }
    }
    releaseTempHostIfUnused(destroyedTargetName, target);
    onCleanNilFloatWindow();
    notifyActiveTargetsChanged();
    qDebug() << "onTabWidgetDestroy: tabCount" << m_tab->count() << ",implCount" << count();
}

void QWoShower::onTabbarDoubleClicked(int index)
{
    if(index < 0) {
        openLocalShell();
        return;
    }
    const QString action = QWoSetting::tabDoubleClickAction();
    if(action == QLatin1String("duplicate")) {
        QWoShowerWidget *impl = m_tab ? m_tab->tabData(index).value<QWoShowerWidget*>() : nullptr;
        if(impl != nullptr && static_cast<ELimitType>(impl->property("ETabLimitType").toInt()) == ELT_SERIALPORT) {
            return;
        }
        duplicateTab(index);
    }else if(action == QLatin1String("close")) {
        closeTab(index);
    }
}

void QWoShower::onCloseThisTabSession()
{
    if(m_tabMenu == nullptr) {
        return;
    }
    QVariant vimpl = m_tabMenu->property(TAB_TARGET_IMPL);
    QWoShowerWidget *impl = vimpl.value<QWoShowerWidget*>();
    if(impl == nullptr) {
        QKxMessageBox::warning(this, tr("alert"), tr("failed to find impl infomation"));
        return;
    }
    detachAndCloseWidget(impl);
}

void QWoShower::onCloseOtherTabSession()
{
    if(m_tabMenu == nullptr) {
        return;
    }
    QVariant vimpl = m_tabMenu->property(TAB_TARGET_IMPL);
    QWoShowerWidget *impl = vimpl.value<QWoShowerWidget*>();
    if(impl == nullptr) {
        QKxMessageBox::warning(this, tr("alert"), tr("failed to find impl infomation"));
        return;
    }
    QList<QWoShowerWidget*> targets;
    for(int i = 0; i < m_tab->count(); i++) {
        QVariant v = m_tab->tabData(i);
        QWoShowerWidget *target = v.value<QWoShowerWidget *>();
        if(target != nullptr && target != impl) {
            targets.append(target);
        }
    }
    for(int i = 0; i < targets.size(); ++i) {
        detachAndCloseWidget(targets.at(i));
    }
}

bool QWoShower::duplicateTab(int idx)
{
    if(idx < 0 || idx >= m_tab->count()) {
        return false;
    }
    QWoShowerWidget *impl = m_tab->tabData(idx).value<QWoShowerWidget*>();
    return duplicateSession(impl);
}

bool QWoShower::duplicateCurrentTab()
{
    return duplicateTab(m_tab ? m_tab->currentIndex() : -1);
}

bool QWoShower::duplicateSession(QWoShowerWidget *impl)
{
    if(impl == nullptr || impl->showerType() == QWoShowerWidget::eSessionManager) {
        return false;
    }

    int origIdx = -1;
    for(int i = 0; i < m_tab->count(); ++i) {
        if(m_tab->tabData(i).value<QWoShowerWidget*>() == impl) {
            origIdx = i;
            break;
        }
    }

    QString target = impl->targetName();
    ELimitType t = static_cast<ELimitType>(impl->property("ETabLimitType").toInt());
    bool ok = false;
    if(t == ELT_LOCALSHELL) {
        QString shellCmd;
        if(QWoPtyTermWidgetImpl *ptyImpl = qobject_cast<QWoPtyTermWidgetImpl*>(impl)) {
            shellCmd = ptyImpl->shellCommand();
        }
        ok = openLocalShell(shellCmd, target);
    }else if(t == ELT_SSH) {
        ok = openSsh(target);
    }else if(t == ELT_SFTP) {
        ok = openSftp(target);
    }else if(t == ELT_TELNET) {
        ok = openTelnet(target);
    }else if(t == ELT_RLOGIN) {
        ok = openRLogin(target);
    }else if(t == ELT_RDP) {
        ok = openMstsc(target);
    }else if(t == ELT_VNC) {
        ok = openVnc(target);
    }else if(t == ELT_WEB) {
#ifdef FOSTERM_ENABLE_WEBVIEW2
        if(QWoWebBrowserWidget *web = qobject_cast<QWoWebBrowserWidget*>(impl)) {
            const bool isFixed = web->property("webFixedTitle").toBool();
            ok = openWebBrowser(web->currentUrl(), target, isFixed);
        }else{
            ok = openWebSession(target);
        }
#else
        ok = openWebSession(target);
#endif
    }else if(t == ELT_SERIALPORT) {
        ok = openSerialPort();
    }

    if(ok && origIdx >= 0) {
        int newIdx = m_tab->currentIndex();
        if(newIdx >= 0 && newIdx != origIdx + 1 && origIdx + 1 < m_tab->count()) {
            m_tab->moveTab(newIdx, origIdx + 1);
            m_tab->setCurrentIndex(origIdx + 1);
        }
    }
    return ok;
}

void QWoShower::moveCurrentTabAfter(QWoShowerWidget *anchor)
{
    if(!m_tab || anchor == nullptr) {
        return;
    }
    int origIdx = -1;
    for(int i = 0; i < m_tab->count(); ++i) {
        if(m_tab->tabData(i).value<QWoShowerWidget*>() == anchor) {
            origIdx = i;
            break;
        }
    }
    const int newIdx = m_tab->currentIndex();
    if(origIdx >= 0 && newIdx >= 0 && newIdx != origIdx + 1 && origIdx + 1 < m_tab->count()) {
        m_tab->moveTab(newIdx, origIdx + 1);
        m_tab->setCurrentIndex(origIdx + 1);
    }
}

QByteArray QWoShower::serializeOpenTabs(int *activeIndex) const
{
    if(activeIndex) {
        *activeIndex = -1;
    }
    if(!m_tab) {
        return QByteArray("[]");
    }
    QJsonArray arr;
    const int curIdx = m_tab->currentIndex();
    for(int i = 0; i < m_tab->count(); ++i) {
        QWoShowerWidget *w = m_tab->tabData(i).value<QWoShowerWidget*>();
        if(!w) {
            continue;
        }
        QJsonObject obj;
        if(w->showerType() == QWoShowerWidget::eSessionManager) {
            obj.insert(QStringLiteral("kind"), QStringLiteral("sessionManager"));
        }else{
            const ELimitType t = static_cast<ELimitType>(w->property("ETabLimitType").toInt());
            const QString target = w->targetName();
            if(t == ELT_LOCALSHELL) {
                obj.insert(QStringLiteral("kind"), QStringLiteral("localShell"));
                obj.insert(QStringLiteral("title"), target);
                if(QWoPtyTermWidgetImpl *ptyImpl = qobject_cast<QWoPtyTermWidgetImpl*>(w)) {
                    obj.insert(QStringLiteral("shellCommand"), ptyImpl->shellCommand());
                }
            }else if(t == ELT_WEB) {
                if(w->property("webFixedTitle").toBool() && !target.isEmpty() && !QWoSshConf::instance()->isTempHost(target)
                   && QWoSshConf::instance()->exists(target)) {
                    obj.insert(QStringLiteral("kind"), QStringLiteral("webSession"));
                    obj.insert(QStringLiteral("target"), target);
                }else{
#ifdef FOSTERM_ENABLE_WEBVIEW2
                    if(QWoWebBrowserWidget *web = qobject_cast<QWoWebBrowserWidget*>(w)) {
                        const QString u = WoWebBrowserUtil::restorableUrl(web->currentUrl());
                        if(!u.isEmpty()) {
                            obj.insert(QStringLiteral("kind"), QStringLiteral("webUrl"));
                            obj.insert(QStringLiteral("url"), u);
                        }
                    }
#endif
                }
            }else if(t == ELT_SSH || t == ELT_SFTP || t == ELT_TELNET || t == ELT_RLOGIN
                     || t == ELT_RDP || t == ELT_VNC || t == ELT_SERIALPORT) {
                if(!target.isEmpty() && !QWoSshConf::instance()->isTempHost(target)
                   && QWoSshConf::instance()->exists(target)) {
                    obj.insert(QStringLiteral("kind"), QStringLiteral("session"));
                    obj.insert(QStringLiteral("target"), target);
                    obj.insert(QStringLiteral("limitType"), static_cast<int>(t));
                }
            }
        }
        if(!obj.isEmpty()) {
            if(i == curIdx && activeIndex) {
                *activeIndex = arr.size();
            }
            arr.append(obj);
        }
    }
    return QJsonDocument(arr).toJson(QJsonDocument::Compact);
}

int QWoShower::restoreOpenTabs(const QByteArray &json, int activeIndex)
{
    if(json.isEmpty()) {
        return 0;
    }
    const QJsonDocument doc = QJsonDocument::fromJson(json);
    if(!doc.isArray()) {
        return 0;
    }
    const QJsonArray arr = doc.array();
    int restored = 0;
    int targetTabIdx = -1;
    for(int i = 0; i < arr.size(); ++i) {
        const QJsonObject obj = arr.at(i).toObject();
        const QString kind = obj.value(QStringLiteral("kind")).toString();
        bool ok = false;
        if(kind == QLatin1String("sessionManager")) {
            ok = openSessionManagerTab(false);
        }else if(kind == QLatin1String("localShell")) {
            ok = openLocalShell(obj.value(QStringLiteral("shellCommand")).toString(),
                                obj.value(QStringLiteral("title")).toString());
        }else if(kind == QLatin1String("webSession")) {
            const QString target = obj.value(QStringLiteral("target")).toString();
            if(!target.isEmpty() && QWoSshConf::instance()->exists(target)) {
                ok = openWebSession(target);
            }
        }else if(kind == QLatin1String("webUrl")) {
#ifdef FOSTERM_ENABLE_WEBVIEW2
            const QString url = WoWebBrowserUtil::restorableUrl(obj.value(QStringLiteral("url")).toString());
            if(!url.isEmpty()) {
                ok = openWebBrowser(url);
            }
#endif
        }else if(kind == QLatin1String("session")) {
            const QString target = obj.value(QStringLiteral("target")).toString();
            const ELimitType t = static_cast<ELimitType>(obj.value(QStringLiteral("limitType")).toInt(-1));
            if(!target.isEmpty() && QWoSshConf::instance()->exists(target)) {
                if(t == ELT_SSH) {
                    ok = openSsh(target);
                }else if(t == ELT_SFTP) {
                    ok = openSftp(target);
                }else if(t == ELT_TELNET) {
                    ok = openTelnet(target);
                }else if(t == ELT_RLOGIN) {
                    ok = openRLogin(target);
                }else if(t == ELT_RDP) {
                    ok = openMstsc(target);
                }else if(t == ELT_VNC) {
                    ok = openVnc(target);
                }else if(t == ELT_SERIALPORT) {
                    ok = openSerialSession(target);
                }else{
                    ok = openHostByTarget(target);
                }
            }
        }
        if(ok) {
            if(i == activeIndex && m_tab) {
                targetTabIdx = m_tab->currentIndex();
            }
            restored++;
        }
    }
    if(m_tab && targetTabIdx >= 0 && targetTabIdx < m_tab->count()) {
        m_tab->setCurrentIndex(targetTabIdx);
    }
    return restored;
}

void QWoShower::onNewTheSameSession()
{
    if(m_tabMenu == nullptr) {
        return;
    }
    QVariant vimpl = m_tabMenu->property(TAB_TARGET_IMPL);
    QWoShowerWidget *impl = vimpl.value<QWoShowerWidget*>();
    duplicateSession(impl);
}

void QWoShower::onOpenSftpForTabSession()
{
    if(m_tabMenu == nullptr) {
        return;
    }
    QVariant vimpl = m_tabMenu->property(TAB_TARGET_IMPL);
    QWoShowerWidget *impl = vimpl.value<QWoShowerWidget*>();
    if(impl == nullptr) {
        return;
    }
    if(openSftp(impl->targetName())) {
        moveCurrentTabAfter(impl);
    }
}

void QWoShower::onCopyTabSessionAddress()
{
    if(m_tabMenu == nullptr) {
        return;
    }
    QVariant vimpl = m_tabMenu->property(TAB_TARGET_IMPL);
    QWoShowerWidget *impl = vimpl.value<QWoShowerWidget*>();
    if(impl == nullptr) {
        return;
    }
    QString target = impl->targetName();
    const HostInfo& hi = QWoSshConf::instance()->find(target);
    if(hi.isValid()) {
        QClipboard *clip = QGuiApplication::clipboard();
        clip->setText(hi.host);
    }
}

void QWoShower::onSessionOptionsForTab()
{
    if(m_tabMenu == nullptr) {
        return;
    }
    QVariant vimpl = m_tabMenu->property(TAB_TARGET_IMPL);
    QWoShowerWidget *impl = vimpl.value<QWoShowerWidget*>();
    if(impl == nullptr) {
        return;
    }
    if(QWoTermWidgetImpl *termImpl = qobject_cast<QWoTermWidgetImpl*>(impl)) {
        QWoTermWidget *tw = qobject_cast<QWoTermWidget*>(termImpl->lastFocusWidget());
        if(tw == nullptr) {
            QList<QPointer<QWoTermWidget>> terms = termImpl->termAll();
            for(int i = 0; i < terms.size(); ++i) {
                if(terms.at(i) != nullptr) {
                    tw = terms.at(i);
                    break;
                }
            }
        }
        if(tw != nullptr) {
            tw->openSessionOptions();
            return;
        }
    }
    onEditThisTabSession();
}

void QWoShower::onToggleLogForTab()
{
    if(m_tabMenu == nullptr) {
        return;
    }
    QVariant vimpl = m_tabMenu->property(TAB_TARGET_IMPL);
    QWoShowerWidget *impl = vimpl.value<QWoShowerWidget*>();
    if(impl == nullptr) {
        return;
    }
    QWoShowerWidget::EHistoryFileState state = impl->historyFileState();
    if(state == QWoShowerWidget::eOtherNoFile || state == QWoShowerWidget::eAllHasFiles) {
        impl->stopOutputHistoryToFile(false);
    }else{
        impl->outputHistoryToFile();
    }
}

void QWoShower::updateTabTarget(QWoShowerWidget *impl)
{
    const QString target = impl->targetName();
    m_widgetTargets.insert(impl, target);
    impl->setProperty(FLOAT_WINDOW_TITLE, "FOSTerm:" + target);
    if(auto *term = qobject_cast<QWoTermWidgetImpl*>(impl)) {
        term->resetTabText();
        return;
    }
    for(int i = 0; i < m_tab->count(); ++i) {
        if(m_tab->tabData(i).value<QWoShowerWidget*>() == impl) {
            m_tab->setTabText(i, target);
            break;
        }
    }
}

void QWoShower::finishSessionSave(QWoShowerWidget *impl, const QString &oldTarget)
{
    auto *conf = QWoSshConf::instance();
    if(conf->isTempHost(oldTarget)) {
        conf->finishTempHostPromotion(oldTarget, impl->targetName(), isTargetReferencedElsewhere(oldTarget, impl));
    }
    updateTabTarget(impl);
}

void QWoShower::onEditThisTabSession()
{
    if(m_tabMenu == nullptr) {
        return;
    }
    QVariant vimpl = m_tabMenu->property(TAB_TARGET_IMPL);
    QWoShowerWidget *impl = vimpl.value<QWoShowerWidget*>();
    if(impl == nullptr) {
        return;
    }
    const QString oldTarget = impl->targetName();
    if(!impl->handleCustomProperties()) {
        return;
    }
    const QString newTarget = impl->targetName();
    if(!newTarget.isEmpty()) {
        finishSessionSave(impl, oldTarget);
#ifdef FOSTERM_ENABLE_WEBVIEW2
        if(QWoWebBrowserWidget *web = qobject_cast<QWoWebBrowserWidget*>(impl)) {
            if(!QWoSshConf::instance()->isTempHost(newTarget)) {
                web->setProperty("webFixedTitle", true);
            }
            const HostInfo updated = QWoSshConf::instance()->find(newTarget);
            if(updated.isValid() && !updated.host.trimmed().isEmpty()) {
                const QString normUrl = WoWebBrowserUtil::normalizeUrl(updated.host);
                if(normUrl != web->currentUrl()) {
                    web->navigate(normUrl);
                }
            }
        }
#endif
        notifyActiveTargetsChanged();
    }
}

void QWoShower::onSaveTempTabSession()
{
    if(m_tabMenu == nullptr) {
        return;
    }
    QVariant vimpl = m_tabMenu->property(TAB_TARGET_IMPL);
    QPointer<QWoShowerWidget> impl = vimpl.value<QWoShowerWidget*>();
    if(impl.isNull()) {
        return;
    }
    QString target = impl->targetName();
    HostInfo hi = QWoSshConf::instance()->find(target);
    if(!hi.isValid()) {
        return;
    }
    QWoSessionProperty dlg(this);
    QObject::connect(&dlg, SIGNAL(readyToConnect(QString,int)), QWoMainWindow::instance(), SLOT(onSessionReadyToConnect(QString,int)));
    dlg.setHostInfo(hi, true);
    int ret = dlg.exec();
    if(ret == QWoSessionProperty::Save || ret == QWoSessionProperty::Connect) {
        QString savedName = dlg.lastSaveName();
        if(!savedName.isEmpty() && !impl.isNull()) {
            impl->setTargetName(savedName);
            finishSessionSave(impl.data(), target);
#ifdef FOSTERM_ENABLE_WEBVIEW2
            if(QWoWebBrowserWidget *web = qobject_cast<QWoWebBrowserWidget*>(impl.data())) {
                web->setProperty("webFixedTitle", true);
            }
#endif
        }
        QWoHostListModel::instance()->refreshList();
        QWoHostTreeModel::instance()->refreshList();
        notifyActiveTargetsChanged();
    }
}

void QWoShower::onFloatThisTabSession()
{
    if(m_tabMenu == nullptr) {
        return;
    }
    QVariant vimpl = m_tabMenu->property(TAB_TARGET_IMPL);
    QWoShowerWidget *impl = vimpl.value<QWoShowerWidget*>();
    if(impl == nullptr) {
        return;
    }

    floatSession(impl, false);
}

void QWoShower::floatSession(QWoShowerWidget *impl, bool full)
{
    for(int i = 0; i < m_tab->count(); i++) {
        QVariant v = m_tab->tabData(i);
        QWoShowerWidget *hit = v.value<QWoShowerWidget*>();
        if(hit == impl) {
            removeWidget(hit);
            m_tab->removeTab(i);
            break;
        }
    }
    QString icon = impl->property(FLOAT_WINDOW_ICON).toString();
    QString title = impl->property(FLOAT_WINDOW_TITLE).toString();
    QWoFloatWindow::EToolType typ = impl->property(FLOAT_WINDOW_TOOLBAR).value<QWoFloatWindow::EToolType>();
    QWoFloatWindow *wfloat = new QWoFloatWindow(impl, this, typ);
    wfloat->setWindowTitle(title);
    wfloat->setWindowIcon(QIcon(icon));
    QRect rtImpl = rect();
    QPoint pt = mapToGlobal(QPoint(0, 0));
    rtImpl.moveTo(pt);
    rtImpl.translate(50, 50);
    wfloat->setGeometry(rtImpl);
    if(full) {
        wfloat->showFullScreen();
    }else{
        wfloat->show();
        wfloat->raise();
    }
    m_floats.append(wfloat);
    emit floatChanged(impl, true);
    notifyActiveTargetsChanged();
}

void QWoShower::forceToCloseTopLevelWidget(QWidget *child)
{
    QWoFloatWindow *wfloat = qobject_cast<QWoFloatWindow*>(child->topLevelWidget());
    if(wfloat != nullptr) {
        wfloat->close();
        return;
    }
    QWoShowerWidget *shower = qobject_cast<QWoShowerWidget*>(child);
    if(shower != nullptr) {
        shower->close();
        return;
    }
    QWidget *parent = child->parentWidget();
    shower = qobject_cast<QWoShowerWidget*>(parent);
    while(parent != nullptr && shower == nullptr){
        parent = parent->parentWidget();
        shower = qobject_cast<QWoShowerWidget*>(parent);
    }
    if(shower != nullptr) {
        shower->close();
    }
}

void QWoShower::onCleanNilFloatWindow()
{
    for(auto it = m_floats.begin(); it != m_floats.end();) {
        QWoFloatWindow* wfloat = *it;
        if(wfloat == nullptr) {
            it = m_floats.erase(it);
        }else{
            it++;
        }
    }
}

void QWoShower::onTabContextMenu(QMouseEvent *ev)
{
    if(ev->buttons() & Qt::RightButton) {
        QMenu menu;
        menu.addAction(QIcon("../private/skins/black/connect.png"), tr("Quick Connect..."), this, SLOT(onOpenQuickConnect()));
        menu.addAction(QIcon("../private/skins/black/manage.png"), tr("Session Manager"), this, SLOT(onOpenRemoteSession()));
        menu.addSeparator();
        menu.addAction(QIcon("../private/skins/black/console.png"), tr("Open local session"), this, SLOT(onOpenLocalSession()));
        menu.addAction(QIcon("../private/skins/black/serialport.png"), tr("Open serialport session"), this, SLOT(onOpenSerialPortSession()));
        menu.exec(QCursor::pos());
    }
}

void QWoShower::onOpenRemoteSession()
{
    openSessionManagerTab(false);
}

void QWoShower::onOpenLocalSession()
{
    openLocalShell();
}

void QWoShower::onOpenSerialPortSession(const QString &portName)
{
    openSerialPort(portName);
}

void QWoShower::onOpenQuickConnect()
{
    emit openQuickConnectRequested();
}

void QWoShower::notifyActiveTargetsChanged()
{
    QStringList targets = activeSessionTargets();
    if(m_sessionManagerTab && static_cast<QObject*>(m_sessionManagerTab.data()) == m_sessionManagerRaw) {
        m_sessionManagerTab->setActiveTargets(targets);
    }
    emit activeTargetsChanged(targets);
}

void QWoShower::releaseTempHostIfUnused(const QString &target, QWidget *exclude)
{
    auto *conf = QWoSshConf::instance();
    if(conf->isTempHost(target) && !isTargetReferencedElsewhere(target, exclude)) {
        conf->removeTempHost(target);
    }
}

bool QWoShower::isTargetReferencedElsewhere(const QString &target, QWidget *exclude) const
{
    auto matchesWidget = [&](QWoShowerWidget *w) -> bool {
        if(w == nullptr || w == exclude) {
            return false;
        }
        auto *impl = qobject_cast<QWoTermWidgetImpl*>(w);
        if(w->targetName() == target && (!impl || impl->isRemoteSession())) {
            return true;
        }
        if(impl) {
            QList<QPointer<QWoTermWidget>> terms = impl->termAll();
            for(int k = 0; k < terms.size(); ++k) {
                QWoTermWidget *tw = terms.at(k);
                if(tw && tw->termType() == QWoTermWidget::ETTRemoteTarget && tw->target() == target) {
                    return true;
                }
            }
        }
        return false;
    };

    for(int i = 0; i < m_tab->count(); ++i) {
        QWoShowerWidget *w = m_tab->tabData(i).value<QWoShowerWidget*>();
        if(matchesWidget(w)) {
            return true;
        }
    }
    for(int i = 0; i < m_floats.size(); ++i) {
        QWoFloatWindow *wf = m_floats.at(i);
        if(wf != nullptr && matchesWidget(wf->childWidget())) {
            return true;
        }
    }
    return false;
}
