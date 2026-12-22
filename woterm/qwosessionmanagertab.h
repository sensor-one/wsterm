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

#include "qwoshowerwidget.h"
#include "qwoglobal.h"

#include <QPointer>
#include <QSet>
#include <QModelIndex>

class QSplitter;
class QTabBar;
class QLineEdit;
class QComboBox;
class QToolButton;
class QPushButton;
class QButtonGroup;
class QStackedWidget;
class QTreeWidget;
class QTreeWidgetItem;
class QLabel;
class QWoTreeView;
class QWoHostListModel;
class QWoHostTreeModel;
class QWoSortFilterProxyModel;
class QWoQuickConnectWidget;
class QWoRecentHistory;
class QContextMenuEvent;
class QAbstractItemModel;

class QWoSessionManagerTab : public QWoShowerWidget
{
    Q_OBJECT
public:
    explicit QWoSessionManagerTab(QTabBar *tab, QWidget *parent = nullptr);
    virtual ~QWoSessionManagerTab();

    void focusQuickConnect();
    void setActiveTargets(const QStringList& targets);
    void bindRecentHistory(QWoRecentHistory *recent);
    void refreshAll();

signals:
    void readyToConnect(const QString& target, int type);
    void readyToConnectBatch(const QStringList& targets, bool samePage);
    void openLocalShellRequested();
    void openLocalShellWithCommandRequested(const QString& command, const QString& title);
    void openSerialPortRequested(const QString& portName = QString());
    void activateSessionTabRequested(const QString& target);

protected:
    virtual bool handleTabMouseEvent(QMouseEvent *ev) override;
    virtual void handleTabContextMenu(QMenu *menu) override;
    virtual QMap<QString, QString> collectUnsafeCloseMessage() override;
    virtual bool handleCustomProperties() override;
    virtual bool isRemoteSession() override;
    virtual bool eventFilter(QObject *obj, QEvent *ev) override;

private slots:
    void onViewFilterClicked(int mode);
    void onProtocolFilterChanged(int idx);
    void onSearchTextChanged(const QString& txt);
    void onConnectSelected();
    void onNewSession();
    void onNewGroup();
    void onEditSelected();
    void onDuplicateSelected();
    void onDeleteSelected();
    void onToggleFavoriteSelected();
    void onSwitchTreeListMode();
    void onExpandAll();
    void onCollapseAll();
    void onRefreshAll();
    void onMigrateSessions();
    void onToggleQuickConnectPane(bool checked);

    void onTreeDoubleClicked(const QModelIndex& idx);
    void onTreeSelectionChanged();
    void onRecentItemDoubleClicked(QTreeWidgetItem *item, int col);
    void onRecentContextMenu(const QPoint& pos);
    void onClearRecentClicked();

    void onDataReset();
    void onRecentHistoryChanged();

    void onOpenSsh();
    void onOpenSftp();
    void onOpenTelnet();
    void onOpenRLogin();
    void onOpenMstsc();
    void onOpenVnc();
    void onOpenInDifferentTabs();
    void onOpenInSameTabSplit();
    void onCopyHostAddress();
    void onActivateExistingTab();

private:
    void buildUi();
    void rebuildRecentList();
    void updateStatusLabel();
    void syncFavoritesToProxy();
    void resizeTreeColumns(bool force = false);
    void resizeRecentColumns();
    Q_INVOKABLE void restoreSessionsExpandState();
    Q_INVOKABLE void saveSessionsExpandState();
    Q_INVOKABLE void scrollToSession(const QString& sessionName);
    Q_INVOKABLE void editSessionLater(const QString& sessionName);
    bool handleTreeContextMenu(QContextMenuEvent *ev);
    QList<HostInfo> selectedHosts() const;
    QString currentSelectedGroup() const;
    void connectHost(const HostInfo& hi);

private:
    QPointer<QTabBar> m_tab;
    QPointer<QSplitter> m_splitter;
    QPointer<QWidget> m_quickPane;
    QPointer<QWoQuickConnectWidget> m_quickConnect;
    QPointer<QWoRecentHistory> m_recentHistory;

    // Filter & toolbar controls
    QPointer<QButtonGroup> m_viewModeGroup;
    QPointer<QComboBox> m_comboProtocol;
    QPointer<QLineEdit> m_editSearch;
    QPointer<QToolButton> m_btnMode;
    QPointer<QToolButton> m_btnExpand;
    QPointer<QToolButton> m_btnCollapse;
    QPointer<QToolButton> m_btnFavorite;
    QPointer<QToolButton> m_btnToggleQuick;

    // Content views
    QPointer<QStackedWidget> m_contentStack;
    QPointer<QWoTreeView> m_tree;
    QPointer<QTreeWidget> m_recentTree;

    // Models
    QPointer<QWoHostListModel> m_listModel;
    QPointer<QWoHostTreeModel> m_treeModel;
    QPointer<QAbstractItemModel> m_model;
    QPointer<QWoSortFilterProxyModel> m_proxyModel;

    // Footer
    QPointer<QLabel> m_lblStatus;

    int m_viewMode; // 0 = All, 1 = Favorites, 2 = Recent
    QSet<QString> m_activeTargets;
    bool m_userResizedTreeColumns = false;
    bool m_resizingTreeColumns = false;
    int m_savedColWidths[3] = {0, 0, 0};
};
