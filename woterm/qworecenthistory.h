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

#ifndef QWORECENTHISTORY_H
#define QWORECENTHISTORY_H

#include <QObject>

class QMenu;
class QWoRecentHistory : public QObject
{
    Q_OBJECT
public:
    struct RecentHistoryData {
        QString name;
        int timeLast;
        int type;
    };
public:
    explicit QWoRecentHistory(QObject *parent = nullptr);
    void update(const QString& name, int type);
    void remove(const QString& name);
    void buildMenu(QMenu *menu);
    QList<RecentHistoryData> recentList() const;
    void clearAll();

signals:
    void readyToConnect(const QString&, int);
    void historyChanged();
private slots:
    void onClearAll();
    void onMenuTriggered();
    void onServerRemove(const QString& name);
private:
    void save();
    Q_INVOKABLE void init();
private:
    QList<RecentHistoryData> m_recents;
};

#endif // QWORECENTHISTORY_H
