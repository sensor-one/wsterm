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

#include "qwotermwidgetimpl.h"

#include <QPointer>

class QTabBar;

class QWoPtyTermWidgetImpl : public QWoTermWidgetImpl
{
    Q_OBJECT
public:
    explicit QWoPtyTermWidgetImpl(const QString& target, int gid, QTabBar *tab, QWidget *parent=nullptr, const QString& shellCommand = QString());
    ~QWoPtyTermWidgetImpl();
    QString shellCommand() const { return m_shellCommand; }
protected:
    virtual QWoTermWidget *createTermWidget(const QString& target, int gid, QWidget *parent);
    virtual bool handleCustomProperties();
    virtual bool isRemoteSession();
private:
    QString m_shellCommand;
};
