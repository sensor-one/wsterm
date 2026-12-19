/*******************************************************************************************
*
* Copyright (C) 2023 Guangzhou AoYiDuo Network Technology Co.,Ltd. All Rights Reserved.
*
* Contact: http://www.aoyiduo.com
*
*   this file is used under the terms of the Apache License, Version 2.0
* more information follow the website: https://www.apache.org/licenses/LICENSE-2.0.txt
*
*******************************************************************************************/

#ifndef QMOABOUTASSIST_H
#define QMOABOUTASSIST_H

#include <QObject>

class QMoAboutAssist : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString currentVersion READ currentVersion CONSTANT)
public:
    explicit QMoAboutAssist(QObject *parent = nullptr);
    QString currentVersion() const;
};

#endif // QMOABOUTASSIST_H
