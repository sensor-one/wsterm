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

#ifndef QWOSORTFILTERPROXYMODEL_H
#define QWOSORTFILTERPROXYMODEL_H

#include <QSortFilterProxyModel>
#include <QSet>
#include <functional>

class QWoSortFilterProxyModel : public QSortFilterProxyModel
{
    Q_OBJECT
public:
    explicit QWoSortFilterProxyModel(int maxColumnCount, QObject *parent = nullptr);
    bool treeWalk(const std::function<bool(const QModelIndex& idx)>& fn) const;
    void setProtocolFilter(int hostType);
    int protocolFilter() const;
    void setFavoriteOnly(bool on);
    bool favoriteOnly() const;
    void setFavoriteSet(const QSet<QString>& favorites);
public:
    Q_INVOKABLE void search(const QString& key);
    Q_INVOKABLE void qmlSearch(const QString& key);
    Q_INVOKABLE void qmlRemove(const QString& name);
protected:
    virtual bool filterAcceptsRow(int sourceRow, const QModelIndex &sourceParent) const override;
private:
    virtual int columnCount(const QModelIndex &parent = QModelIndex()) const override;
    bool treeWalk(const QModelIndex& idx, const std::function<bool(const QModelIndex& idx)>& fn) const;
private:
    int m_maxColumnCount;
    int m_protocolFilter;
    bool m_favoriteOnly;
    QSet<QString> m_favorites;
};

#endif // QWOSORTFILTERPROXYMODEL_H
