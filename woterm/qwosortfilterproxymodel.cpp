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

#include "qwosortfilterproxymodel.h"
#include "qwohostlistmodel.h"
#include "qwoglobal.h"

QWoSortFilterProxyModel::QWoSortFilterProxyModel(int maxColumn, QObject *parent)
    : QSortFilterProxyModel(parent)
    , m_maxColumnCount(maxColumn)
    , m_protocolFilter(All)
    , m_favoriteOnly(false)
{

}

void QWoSortFilterProxyModel::setProtocolFilter(int hostType)
{
    if(m_protocolFilter == hostType) {
        return;
    }
    m_protocolFilter = hostType;
    invalidateFilter();
}

int QWoSortFilterProxyModel::protocolFilter() const
{
    return m_protocolFilter;
}

void QWoSortFilterProxyModel::setFavoriteOnly(bool on)
{
    if(m_favoriteOnly == on) {
        return;
    }
    m_favoriteOnly = on;
    invalidateFilter();
}

bool QWoSortFilterProxyModel::favoriteOnly() const
{
    return m_favoriteOnly;
}

void QWoSortFilterProxyModel::setFavoriteSet(const QSet<QString> &favorites)
{
    m_favorites = favorites;
    if(m_favoriteOnly) {
        invalidateFilter();
    }
}

bool QWoSortFilterProxyModel::filterAcceptsRow(int sourceRow, const QModelIndex &sourceParent) const
{
    QAbstractItemModel *src = sourceModel();
    if(src == nullptr) {
        return false;
    }
    QModelIndex idx = src->index(sourceRow, 0, sourceParent);
    if(!idx.isValid()) {
        return false;
    }

    QVariant groupVar = idx.data(ROLE_GROUP);
    if(groupVar.isValid()) {
        // Group node: if no extra filter is active, delegate to base (respects recursive filtering)
        if(m_protocolFilter == All && !m_favoriteOnly && filterRegExp().pattern().isEmpty()) {
            return true;
        }
        // Only show group if at least one child matches
        int childRows = src->rowCount(idx);
        for(int i = 0; i < childRows; ++i) {
            if(filterAcceptsRow(i, idx)) {
                return true;
            }
        }
        return false;
    }

    QVariant hostVar = idx.data(ROLE_HOSTINFO);
    if(hostVar.isValid()) {
        const HostInfo &hi = hostVar.value<HostInfo>();
        if(m_protocolFilter != All) {
            if(m_protocolFilter == SshBase) {
                if(hi.type != SshWithSftp && hi.type != SftpOnly) {
                    return false;
                }
            }else if(static_cast<int>(hi.type) != m_protocolFilter) {
                return false;
            }
        }
        if(m_favoriteOnly && !m_favorites.contains(hi.name)) {
            return false;
        }
    }

    return QSortFilterProxyModel::filterAcceptsRow(sourceRow, sourceParent);
}

bool QWoSortFilterProxyModel::treeWalk(const std::function<bool (const QModelIndex &)> &fn) const
{
    QModelIndex idx = index(0, 0);
    do {
        if(!treeWalk(idx, fn)) {
            return false;
        }
        idx = idx.siblingAtRow(idx.row()+1);
    }while(idx.isValid());
    return true;
}


void QWoSortFilterProxyModel::search(const QString &key)
{
    QStringList sets = key.split(' ');
    for(QStringList::iterator iter = sets.begin(); iter != sets.end(); ) {
        if(*iter == "") {
            iter = sets.erase(iter);
        }else{
            iter++;
        }
    }

    QRegExp regex(sets.join(".*"), Qt::CaseInsensitive);
    regex.setPatternSyntax(QRegExp::RegExp2);
    setFilterRegExp(regex);
}

void QWoSortFilterProxyModel::qmlSearch(const QString &key) {
    search(key);
}

void QWoSortFilterProxyModel::qmlRemove(const QString &name)
{
    QWoHostListModel *model = qobject_cast<QWoHostListModel*>(sourceModel());
    if(model) {
        model->qmlRemove(name);
    }
}

int QWoSortFilterProxyModel::columnCount(const QModelIndex &parent) const
{
    int cnt = QSortFilterProxyModel::columnCount(parent);
    if(cnt > m_maxColumnCount) {
        return m_maxColumnCount;
    }
    return cnt;
}

bool QWoSortFilterProxyModel::treeWalk(const QModelIndex &idx, const std::function<bool (const QModelIndex &)> &fn) const
{
    if(!idx.isValid()) {
        return true;
    }
    if(!fn(idx)) {
        return false;
    }
    int count = rowCount(idx);
    for(int i = 0; i < count; i++) {
        if(!treeWalk(idx.child(i, 0), fn)) {
            return false;
        }
    }
    return true;
}
