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

#include <QDialog>
#include <QPointer>
#include <QVariantMap>

class QWoQuickConnectWidget;
class QShowEvent;

class QWoQuickConnectDialog : public QDialog
{
    Q_OBJECT
public:
    explicit QWoQuickConnectDialog(QWidget *parent = nullptr);
    virtual ~QWoQuickConnectDialog();

    void setInitialInput(const QString& uri);
    void setProtocol(int openType);
    void setTargetGroup(const QString& group);
    void populateFromHistoryEntry(const QVariantMap& entry);

signals:
    void readyToConnect(const QString& target, int type);
    void openLocalShellRequested();
    void openLocalShellWithCommandRequested(const QString& command, const QString& title);
    void openSerialPortRequested(const QString& portName = QString());
    void sessionSaved(const QString& name);

protected:
    virtual void showEvent(QShowEvent *ev) override;

private:
    QPointer<QWoQuickConnectWidget> m_widget;
};
