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

#include <QWidget>
#include <QPointer>
#include <QSet>
#include <QModelIndex>
#include "qwoglobal.h"

class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QPushButton;
class QToolButton;
class QComboBox;
class QTabWidget;
class QWoHostListModel;
class QWoHostTreeModel;
class QWoSortFilterProxyModel;
class QWoTreeView;
class QWoRecentHistory;
class QMenu;
class QAction;
class QPlainTextEdit;
class QAbstractItemModel;
class QContextMenuEvent;
class QKeyEvent;

class QWoSessionList : public QWidget
{
    Q_OBJECT
public:
    explicit QWoSessionList(QWidget *parent=nullptr);
    virtual ~QWoSessionList();

    void bindRecentHistory(QWoRecentHistory *recent);
    void setActiveTargets(const QStringList& targets);

signals:
    void aboutToClose(QCloseEvent* event);
    void readyToConnect(const QString& target, int type);
    void readyToConnectBatch(const QStringList& targets, bool samePage);
    void openQuickConnectRequested(const QString& initialUri);
    void openLocalShellRequested();
    void openLocalShellWithCommandRequested(const QString& command, const QString& title);
    void openSerialPortRequested(const QString& portName = QString());
    void activateSessionTabRequested(const QString& target);

private:
    void buildUi();
    void refreshList();
    void rebuildFavoritesList();
    void rebuildRecentList();
    void tryToConnect(const HostInfo& hi);
    QList<HostInfo> selectedHosts() const;
    QString currentSelectedGroup() const;

private slots:
    void onReloadSessionList();
    void onEditTextChanged(const QString& txt);
    void onProtocolFilterChanged(int idx);
    void onSubTabChanged(int idx);
    void onListItemDoubleClicked(const QModelIndex& item);
    void onListCurrentItemChanged(const QModelIndex& item);
    void onListReturnKeyPressed();
    void onEditReturnPressed();
    void onListViewItemOpenSsh();
    void onListViewItemOpenSftp();
    void onListViewItemOpenTelnet();
    void onListViewItemOpenRLogin();
    void onListViewItemOpenMstsc();
    void onListViewItemOpenVnc();
    void onListViewItemOpenSerialPort();
    void onListViewItemReload();
    void onListViewItemModify();
    void onListViewItemAdd();
    void onListViewItemAddGroup();
    void onListViewItemCopy();
    void onListViewItemCopyAddress();
    void onListViewItemDelete();
    void onListViewItemToggleFavorite();
    void onListViewItemOpenDifferentTabs();
    void onListViewItemOpenSameTabSplit();
    void onListViewItemActivateTab();
    void onListViewGroupLayout();
    void onExpandAllClicked();
    void onCollapseAllClicked();
    void onQuickConnectButtonClicked();
    void onToggleDetailsClicked(bool checked);

    void onFavoriteItemDoubleClicked(QListWidgetItem *item);
    void onFavoriteContextMenu(const QPoint& pos);
    void onRecentItemDoubleClicked(QListWidgetItem *item);
    void onRecentContextMenu(const QPoint& pos);
    void onClearRecentClicked();
    void onDataReset();
    void onRecentHistoryChanged();

private:
    bool handleListViewContextMenu(QContextMenuEvent *ev);
    void tryToRestoreSessionsExpandState();
    Q_INVOKABLE void restoreSessionsExpandState();
    Q_INVOKABLE void saveSessionsExpandState();
    void handleFilterInputKeyEvent(QKeyEvent *ke);
    Q_INVOKABLE void sessionEditLater(const QString& sessionName);
    Q_INVOKABLE void scrollToSession(const QString& sessionName);

protected:
    void closeEvent(QCloseEvent *event) override;
    bool eventFilter(QObject *obj, QEvent *ev) override;

private:
    QModelIndex first();
    QModelIndex next(const QModelIndex& idx);
    QModelIndex prev(const QModelIndex& idx);

private:
    QPointer<QWoHostListModel> m_listModel;
    QPointer<QWoHostTreeModel> m_treeModel;
    QPointer<QAbstractItemModel> m_model;
    QPointer<QWoSortFilterProxyModel> m_proxyModel;
    QPointer<QWoRecentHistory> m_recentHistory;

    QPointer<QToolButton> m_btnModel;
    QPointer<QToolButton> m_btnExpand;
    QPointer<QToolButton> m_btnCollapse;
    QPointer<QToolButton> m_btnDetailsToggle;
    QPointer<QTabWidget> m_tabWidget;
    QPointer<QComboBox> m_comboProtocol;
    QPointer<QLineEdit> m_input;
    QPointer<QWoTreeView> m_tree;
    QPointer<QListWidget> m_favList;
    QPointer<QListWidget> m_recentList;
    QPointer<QPlainTextEdit> m_info;
    QPointer<QMenu> m_menu;

    QSet<QString> m_activeTargets;
};
