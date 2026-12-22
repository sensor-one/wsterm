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

#include "qwosshtermwidgetimpl.h"
#include "qwoglobal.h"
#include "qwoshower.h"
#include "qwosshtermwidget.h"
#include "qwomainwindow.h"
#include "qkxver.h"

#include <QTimer>
#include <QMenu>


QWoSshTermWidgetImpl::QWoSshTermWidgetImpl(const QString& target, int gid, QTabBar *tab, QWidget *parent)
    : QWoTermWidgetImpl(target, gid, tab, parent)
{

}

QWoSshTermWidgetImpl::~QWoSshTermWidgetImpl()
{

}

QString QWoSshTermWidgetImpl::currentRemotePath(int preferGid, const QString &preferTarget) const
{
    auto tryPane = [](QWoTermWidget *w) -> QString {
        QWoSshTermWidget *ssh = qobject_cast<QWoSshTermWidget*>(w);
        if(ssh == nullptr) {
            return QString();
        }
        return ssh->currentRemotePath();
    };
    auto paneMatches = [&](QWoTermWidget *w, bool requireGid) -> bool {
        QWoSshTermWidget *ssh = qobject_cast<QWoSshTermWidget*>(w);
        if(ssh == nullptr) {
            return false;
        }
        if(requireGid && preferGid > 0 && ssh->gid() == preferGid) {
            return true;
        }
        if(!requireGid && !preferTarget.isEmpty() && ssh->target() == preferTarget) {
            return true;
        }
        return preferGid <= 0 && preferTarget.isEmpty();
    };

    QWoTermWidget *focused = qobject_cast<QWoTermWidget*>(const_cast<QWoSshTermWidgetImpl*>(this)->lastFocusWidget());
    if(focused && (paneMatches(focused, true) || paneMatches(focused, false))) {
        QString p = tryPane(focused);
        if(!p.isEmpty()) {
            return p;
        }
    }
    if(preferGid > 0) {
        for(const QPointer<QWoTermWidget> &w : m_terms) {
            if(paneMatches(w, true)) {
                QString p = tryPane(w);
                if(!p.isEmpty()) {
                    return p;
                }
            }
        }
    }
    for(const QPointer<QWoTermWidget> &w : m_terms) {
        if(paneMatches(w, false)) {
            QString p = tryPane(w);
            if(!p.isEmpty()) {
                return p;
            }
        }
    }
    return QString();
}

QWoTermWidget *QWoSshTermWidgetImpl::createTermWidget(const QString &target, int gid, QWidget *parent)
{
    QWoSshTermWidget *w = new QWoSshTermWidget(target, gid, parent);
    QString name = tr("%1:%2").arg(increaseId()).arg(target);
    w->setTermName(name);
    w->setObjectName(name);
    w->setImplementWidget(this);

    QObject::connect(w, SIGNAL(activePathArrived(QString)), this, SLOT(onActivePathArrived(QString)), Qt::UniqueConnection);
    return w;
}

void QWoSshTermWidgetImpl::onTermAttached(QWoTermWidget *term)
{
    QWoSshTermWidget *w = qobject_cast<QWoSshTermWidget*>(term);
    if(w == nullptr) {
        return;
    }
    QObject::connect(w, SIGNAL(activePathArrived(QString)), this, SLOT(onActivePathArrived(QString)), Qt::UniqueConnection);
}

void QWoSshTermWidgetImpl::handleTabContextMenu(QMenu *menu)
{
    QWoTermWidgetImpl::handleTabContextMenu(menu);
    menu->addAction(tr("Multiplexing sftp sessions"), this, SLOT(onNewSftpSession()));
    menu->addAction(tr("Multiplexing ssh sessions"), this, SLOT(onNewSshSession()));
}

QWoShowerWidget::ESessionState QWoSshTermWidgetImpl::sessionState()
{
    QWoSshTermWidget *term = qobject_cast<QWoSshTermWidget*>(lastFocusWidget());
    if(term == nullptr || !term->isConnected()) {
        return eDisconnected;
    }

    for(auto it = m_terms.begin(); it != m_terms.end(); it++) {
        QWoSshTermWidget *term = qobject_cast<QWoSshTermWidget*>(*it);
        if(term == nullptr || !term->isConnected()) {
            return eOtherDisconnected;
        }
    }
    return eAllConnected;
}

void QWoSshTermWidgetImpl::stopSession()
{
    QWoSshTermWidget *term = qobject_cast<QWoSshTermWidget*>(lastFocusWidget());
    if(term == nullptr) {
        return;
    }
    term->stop();
}

void QWoSshTermWidgetImpl::reconnectSession(bool all)
{
    if(!all) {
        QWoSshTermWidget *term = qobject_cast<QWoSshTermWidget*>(lastFocusWidget());
        if(term == nullptr) {
            return;
        }
        term->reconnect(true);
        return;
    }
    for(auto it = m_terms.begin(); it != m_terms.end(); it++) {
        QWoSshTermWidget *term = qobject_cast<QWoSshTermWidget*>(*it);
        if(term == nullptr) {
            continue;
        }
        if(!term->isConnected()) {
            term->reconnect(true);
        }
    }
}

QWoShowerWidget::EHistoryFileState QWoSshTermWidgetImpl::historyFileState()
{
    QWoSshTermWidget *term = qobject_cast<QWoSshTermWidget*>(lastFocusWidget());
    if(term == nullptr || !term->hasHistoryFile()) {
        return eNoFile;
    }

    for(auto it = m_terms.begin(); it != m_terms.end(); it++) {
        QWoSshTermWidget *term = qobject_cast<QWoSshTermWidget*>(*it);
        if(term == nullptr || !term->hasHistoryFile()) {
            return eOtherNoFile;
        }
    }
    return eAllHasFiles;
}

void QWoSshTermWidgetImpl::outputHistoryToFile()
{
    QWoSshTermWidget *term = qobject_cast<QWoSshTermWidget*>(lastFocusWidget());
    if(term == nullptr) {
        return;
    }
    term->outputHistoryToFile();
}

void QWoSshTermWidgetImpl::stopOutputHistoryToFile(bool all)
{
    if(!all) {
        QWoSshTermWidget *term = qobject_cast<QWoSshTermWidget*>(lastFocusWidget());
        if(term == nullptr) {
            return;
        }
        term->stopOutputHistoryFile();
        return;
    }
    for(auto it = m_terms.begin(); it != m_terms.end(); it++) {
        QWoSshTermWidget *term = qobject_cast<QWoSshTermWidget*>(*it);
        if(term == nullptr) {
            continue;
        }
        if(term->hasHistoryFile()) {
            term->stopOutputHistoryFile();
        }
    }
}

void QWoSshTermWidgetImpl::onNewSftpSession()
{
    QWoShower *shower = QWoMainWindow::instance()->shower();
    if(shower->openSftp(m_target, m_gid)) {
        shower->moveCurrentTabAfter(this);
    }
}

void QWoSshTermWidgetImpl::onNewSshSession()
{
    QWoShower *shower = QWoMainWindow::instance()->shower();
    if(shower->openSsh(m_target, m_gid)) {
        shower->moveCurrentTabAfter(this);
    }
}

void QWoSshTermWidgetImpl::onActivePathArrived(const QString &path)
{
    QWoSshTermWidget *term = qobject_cast<QWoSshTermWidget*>(sender());
    QString target = term ? term->target() : m_target;
    int gid = term ? term->gid() : m_gid;
    emit activePathChanged(target, gid, path);
}
