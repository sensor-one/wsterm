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

#include "qwoquickconnectdialog.h"
#include "qwoquickconnectwidget.h"

#include <QVBoxLayout>
#include <QIcon>
#include <QShowEvent>

QWoQuickConnectDialog::QWoQuickConnectDialog(QWidget *parent)
    : QDialog(parent)
{
    Qt::WindowFlags flags = windowFlags();
    setWindowFlags(flags & ~Qt::WindowContextHelpButtonHint);
    setWindowTitle(tr("Quick Connect"));
    setWindowIcon(QIcon("../private/skins/black/connect.png"));
    setMinimumWidth(460);

    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    m_widget = new QWoQuickConnectWidget(false, this);
    layout->addWidget(m_widget);

    QObject::connect(m_widget, SIGNAL(readyToConnect(QString,int)), this, SIGNAL(readyToConnect(QString,int)));
    QObject::connect(m_widget, SIGNAL(openLocalShellRequested()), this, SIGNAL(openLocalShellRequested()));
    QObject::connect(m_widget, SIGNAL(openLocalShellWithCommandRequested(QString,QString)), this, SIGNAL(openLocalShellWithCommandRequested(QString,QString)));
    QObject::connect(m_widget, SIGNAL(openSerialPortRequested(QString)), this, SIGNAL(openSerialPortRequested(QString)));
    QObject::connect(m_widget, SIGNAL(sessionSaved(QString)), this, SIGNAL(sessionSaved(QString)));
    QObject::connect(m_widget, SIGNAL(connectTriggered()), this, SLOT(accept()));
    QObject::connect(m_widget, SIGNAL(cancelRequested()), this, SLOT(reject()));
}

QWoQuickConnectDialog::~QWoQuickConnectDialog()
{
}

void QWoQuickConnectDialog::setInitialInput(const QString &uri)
{
    if(m_widget) {
        m_widget->setInitialInput(uri);
    }
}

void QWoQuickConnectDialog::setProtocol(int openType)
{
    if(m_widget) {
        m_widget->setProtocol(openType);
    }
}

void QWoQuickConnectDialog::setTargetGroup(const QString &group)
{
    if(m_widget) {
        m_widget->setTargetGroup(group);
    }
}

void QWoQuickConnectDialog::populateFromHistoryEntry(const QVariantMap &entry)
{
    if(m_widget) {
        m_widget->populateFromHistoryEntry(entry);
    }
}

void QWoQuickConnectDialog::showEvent(QShowEvent *ev)
{
    QDialog::showEvent(ev);
    if(m_widget) {
        m_widget->focusPrimaryInput();
    }
}
