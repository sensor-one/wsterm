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

#include "qwosessionlist.h"
#include "qwosetting.h"
#include "qwosshconf.h"
#include "qwohostlistmodel.h"
#include "qwohosttreemodel.h"
#include "qwotreeview.h"
#include "qwosessionproperty.h"
#include "qwogroupinputdialog.h"
#include "qwosortfilterproxymodel.h"
#include "qwoquickconnectwidget.h"
#include "qworecenthistory.h"
#include "qkxmessagebox.h"
#include "qwoutils.h"

#include <QCloseEvent>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QListWidget>
#include <QComboBox>
#include <QTabWidget>
#include <QToolButton>
#include <QPushButton>
#include <QFrame>
#include <QRegExp>
#include <QDebug>
#include <QTimer>
#include <QMenu>
#include <QAction>
#include <QPlainTextEdit>
#include <QContextMenuEvent>
#include <QKeyEvent>
#include <QItemSelectionModel>
#include <QClipboard>
#include <QGuiApplication>

QWoSessionList::QWoSessionList(QWidget *parent)
    : QWidget(parent)
{
    setObjectName("sessionListPanel");
    buildUi();

    QObject::connect(QWoSshConf::instance(), SIGNAL(dataReset()), this, SLOT(onDataReset()));
}

QWoSessionList::~QWoSessionList()
{
    if(m_menu) {
        delete m_menu;
    }
}

void QWoSessionList::bindRecentHistory(QWoRecentHistory *recent)
{
    if(m_recentHistory == recent) {
        return;
    }
    if(m_recentHistory) {
        QObject::disconnect(m_recentHistory, SIGNAL(historyChanged()), this, SLOT(onRecentHistoryChanged()));
    }
    m_recentHistory = recent;
    if(m_recentHistory) {
        QObject::connect(m_recentHistory, SIGNAL(historyChanged()), this, SLOT(onRecentHistoryChanged()));
    }
    rebuildRecentList();
}

void QWoSessionList::setActiveTargets(const QStringList &targets)
{
    m_activeTargets.clear();
    for(int i = 0; i < targets.size(); ++i) {
        m_activeTargets.insert(targets.at(i));
    }
    rebuildFavoritesList();
}

void QWoSessionList::buildUi()
{
    QVBoxLayout *layout = new QVBoxLayout(this);
    setLayout(layout);
    layout->setSpacing(4);
    layout->setContentsMargins(4, 4, 4, 4);

    // 1. Top WindTerm-style compact toolbar
    {
        QHBoxLayout *toolLayout = new QHBoxLayout();
        toolLayout->setContentsMargins(0, 0, 0, 0);
        toolLayout->setSpacing(2);

        auto makeBtn = [=](const QString& iconPath, const QString& tip) -> QToolButton* {
            QToolButton *btn = new QToolButton(this);
            btn->setObjectName("sessionToolBtn");
            btn->setIcon(QIcon(iconPath));
            btn->setIconSize(QSize(15, 15));
            btn->setToolTip(tip);
            btn->setFixedSize(24, 24);
            return btn;
        };

        QToolButton *btnAdd = makeBtn("../private/skins/black/add2.png", tr("New session"));
        QToolButton *btnGroup = makeBtn("../private/skins/black/mkdir.png", tr("New group"));
        QToolButton *btnQuick = makeBtn("../private/skins/black/connect.png", tr("Quick Connect (Alt+Q)"));
        m_btnModel = makeBtn("../private/skins/black/tree.png", tr("Switch Tree / List view"));
        m_btnModel->setObjectName("modelLayout");
        m_btnExpand = makeBtn("../private/skins/black/down.png", tr("Expand all groups"));
        m_btnCollapse = makeBtn("../private/skins/black/up.png", tr("Collapse all groups"));
        QToolButton *btnReload = makeBtn("../private/skins/black/reload.png", tr("Refresh session list"));

        toolLayout->addWidget(btnAdd);
        toolLayout->addWidget(btnGroup);
        toolLayout->addWidget(btnQuick);
        toolLayout->addStretch(1);
        toolLayout->addWidget(m_btnModel);
        toolLayout->addWidget(m_btnExpand);
        toolLayout->addWidget(m_btnCollapse);
        toolLayout->addWidget(btnReload);
        layout->addLayout(toolLayout);

        QObject::connect(btnAdd, SIGNAL(clicked()), this, SLOT(onListViewItemAdd()));
        QObject::connect(btnGroup, SIGNAL(clicked()), this, SLOT(onListViewItemAddGroup()));
        QObject::connect(btnQuick, SIGNAL(clicked()), this, SLOT(onQuickConnectButtonClicked()));
        QObject::connect(m_btnModel, SIGNAL(clicked()), this, SLOT(onListViewGroupLayout()));
        QObject::connect(m_btnExpand, SIGNAL(clicked()), this, SLOT(onExpandAllClicked()));
        QObject::connect(m_btnCollapse, SIGNAL(clicked()), this, SLOT(onCollapseAllClicked()));
        QObject::connect(btnReload, SIGNAL(clicked()), this, SLOT(onListViewItemReload()));
    }

    // 2. Multi-tab panel: Sessions / Favorites / Recent
    m_tabWidget = new QTabWidget(this);
    m_tabWidget->setObjectName("sessionSideTabs");
    m_tabWidget->setDocumentMode(true);
    layout->addWidget(m_tabWidget, 1);

    // ---- Tab 0: Sessions ----
    {
        QWidget *tabSessions = new QWidget(m_tabWidget);
        QVBoxLayout *sLayout = new QVBoxLayout(tabSessions);
        sLayout->setContentsMargins(0, 4, 0, 0);
        sLayout->setSpacing(4);

        // Search + protocol filter
        QHBoxLayout *searchRow = new QHBoxLayout();
        searchRow->setContentsMargins(0, 0, 0, 0);
        searchRow->setSpacing(3);

        m_input = new QLineEdit(tabSessions);
        m_input->setClearButtonEnabled(true);
        m_input->setPlaceholderText(tr("Filter sessions..."));
        m_input->installEventFilter(this);

        m_comboProtocol = new QComboBox(tabSessions);
        m_comboProtocol->setFixedWidth(74);
        m_comboProtocol->addItem(tr("All"), static_cast<int>(All));
        m_comboProtocol->addItem("SSH", static_cast<int>(SshWithSftp));
        m_comboProtocol->addItem("SFTP", static_cast<int>(SftpOnly));
        m_comboProtocol->addItem("Telnet", static_cast<int>(Telnet));
        m_comboProtocol->addItem("RLogin", static_cast<int>(RLogin));
        m_comboProtocol->addItem("RDP", static_cast<int>(Mstsc));
        m_comboProtocol->addItem("VNC", static_cast<int>(Vnc));
        m_comboProtocol->addItem("Web", static_cast<int>(WebBrowser));

        searchRow->addWidget(m_input, 1);
        searchRow->addWidget(m_comboProtocol);
        sLayout->addLayout(searchRow);

        m_tree = new QWoTreeView(tabSessions);
        m_tree->installEventFilter(this);
        m_tree->setSelectionBehavior(QAbstractItemView::SelectRows);
        m_tree->setEditTriggers(QAbstractItemView::NoEditTriggers);
        m_tree->setSelectionMode(QAbstractItemView::MultiSelection);
        m_tree->setIndentation(14);
        m_tree->setIconSize(QSize(16, 16));
        m_tree->setUniformRowHeights(true);
        m_tree->setHeaderHidden(true);
        sLayout->addWidget(m_tree, 1);

        m_listModel = QWoHostListModel::instance();
        m_treeModel = QWoHostTreeModel::instance();

        QObject::connect(m_treeModel.data(), &QAbstractItemModel::modelReset, this, [=]() {
            tryToRestoreSessionsExpandState();
        });

        m_proxyModel = new QWoSortFilterProxyModel(1, this);
        m_proxyModel->setRecursiveFilteringEnabled(true);

        if(QWoSetting::isListModel("docker")) {
            m_btnModel->setIcon(QIcon("../private/skins/black/list.png"));
            m_proxyModel->setSourceModel(m_listModel);
            m_model = m_listModel;
        }else{
            m_btnModel->setIcon(QIcon("../private/skins/black/tree.png"));
            m_proxyModel->setSourceModel(m_treeModel);
            m_model = m_treeModel;
        }
        m_tree->setModel(m_proxyModel);
        m_tree->setGroupDragReorderEnabled(true);
        QObject::connect(m_tree, &QWoTreeView::groupOrderChangeRequested, this,
                         [this](const QString &src, const QString &dst, bool after) {
            if(m_model != m_treeModel || (m_input && !m_input->text().trimmed().isEmpty())) {
                return;
            }
            if(QWoSshConf::instance()->moveGroupRelative(src, dst, after)) {
                m_treeModel->refreshList();
            }
        });

        QObject::connect(m_input, SIGNAL(returnPressed()), this, SLOT(onEditReturnPressed()));
        QObject::connect(m_input, SIGNAL(textChanged(QString)), this, SLOT(onEditTextChanged(QString)));
        QObject::connect(m_comboProtocol, SIGNAL(currentIndexChanged(int)), this, SLOT(onProtocolFilterChanged(int)));
        QObject::connect(m_tree, SIGNAL(doubleClicked(QModelIndex)), this, SLOT(onListItemDoubleClicked(QModelIndex)));
        QObject::connect(m_tree, SIGNAL(itemChanged(QModelIndex)), this, SLOT(onListCurrentItemChanged(QModelIndex)));
        QObject::connect(m_tree, SIGNAL(returnKeyPressed()), this, SLOT(onListReturnKeyPressed()));

        QObject::connect((QWoTreeView*)m_tree, &QTreeView::expanded, this, [=](const QModelIndex& idx) {
            if(idx.data(ROLE_GROUP).isValid() && m_input->text().isEmpty()) {
                saveSessionsExpandState();
            }
        });
        QObject::connect((QWoTreeView*)m_tree, &QTreeView::collapsed, this, [=](const QModelIndex& idx) {
            if(idx.data(ROLE_GROUP).isValid() && m_input->text().isEmpty()) {
                saveSessionsExpandState();
            }
        });

        m_tabWidget->addTab(tabSessions, QIcon("../private/skins/black/nodes.png"), tr("Sessions"));
    }

    // ---- Tab 1: Favorites ----
    {
        QWidget *tabFav = new QWidget(m_tabWidget);
        QVBoxLayout *fLayout = new QVBoxLayout(tabFav);
        fLayout->setContentsMargins(0, 4, 0, 0);
        fLayout->setSpacing(4);

        m_favList = new QListWidget(tabFav);
        m_favList->setContextMenuPolicy(Qt::CustomContextMenu);
        fLayout->addWidget(m_favList, 1);

        QObject::connect(m_favList, SIGNAL(itemDoubleClicked(QListWidgetItem*)),
                         this, SLOT(onFavoriteItemDoubleClicked(QListWidgetItem*)));
        QObject::connect(m_favList, SIGNAL(customContextMenuRequested(QPoint)),
                         this, SLOT(onFavoriteContextMenu(QPoint)));

        m_tabWidget->addTab(tabFav, QIcon("../private/skins/black/mark.png"), tr("Favorites"));
    }

    // ---- Tab 2: Recent ----
    {
        QWidget *tabRec = new QWidget(m_tabWidget);
        QVBoxLayout *rLayout = new QVBoxLayout(tabRec);
        rLayout->setContentsMargins(0, 4, 0, 0);
        rLayout->setSpacing(4);

        m_recentList = new QListWidget(tabRec);
        m_recentList->setContextMenuPolicy(Qt::CustomContextMenu);
        rLayout->addWidget(m_recentList, 1);

        QHBoxLayout *rFoot = new QHBoxLayout();
        rFoot->setContentsMargins(0, 0, 0, 0);
        rFoot->addStretch(1);
        QToolButton *btnClear = new QToolButton(tabRec);
        btnClear->setObjectName("sessionToolBtn");
        btnClear->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        btnClear->setIcon(QIcon("../private/skins/black/removeall.png"));
        btnClear->setText(tr("Clear"));
        rFoot->addWidget(btnClear);
        rLayout->addLayout(rFoot);

        QObject::connect(m_recentList, SIGNAL(itemDoubleClicked(QListWidgetItem*)),
                         this, SLOT(onRecentItemDoubleClicked(QListWidgetItem*)));
        QObject::connect(m_recentList, SIGNAL(customContextMenuRequested(QPoint)),
                         this, SLOT(onRecentContextMenu(QPoint)));
        QObject::connect(btnClear, SIGNAL(clicked()), this, SLOT(onClearRecentClicked()));

        m_tabWidget->addTab(tabRec, QIcon("../private/skins/black/history.png"), tr("Recent"));
    }

    QObject::connect(m_tabWidget, SIGNAL(currentChanged(int)), this, SLOT(onSubTabChanged(int)));

    // 3. Collapsible Session Details Box
    {
        QHBoxLayout *detHeader = new QHBoxLayout();
        detHeader->setContentsMargins(0, 0, 0, 0);
        detHeader->setSpacing(4);
        m_btnDetailsToggle = new QToolButton(this);
        m_btnDetailsToggle->setObjectName("sessionToolBtn");
        m_btnDetailsToggle->setCheckable(true);
        bool showDetails = QWoSetting::value("sessionList/showDetails", true).toBool();
        m_btnDetailsToggle->setChecked(showDetails);
        m_btnDetailsToggle->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        m_btnDetailsToggle->setIcon(QIcon(showDetails ? "../private/skins/black/down.png" : "../private/skins/black/right.png"));
        m_btnDetailsToggle->setText(tr("Session Info"));
        detHeader->addWidget(m_btnDetailsToggle);
        detHeader->addStretch(1);
        layout->addLayout(detHeader);

        m_info = new QPlainTextEdit(this);
        m_info->setReadOnly(true);
        m_info->setFixedHeight(105);
        m_info->setVisible(showDetails);
        layout->addWidget(m_info);

        QObject::connect(m_btnDetailsToggle, SIGNAL(toggled(bool)), this, SLOT(onToggleDetailsClicked(bool)));
    }

    // 4. Bottom Quick Launch Bar (Local Shell & SerialPort)
    {
        QHBoxLayout *footRow = new QHBoxLayout();
        footRow->setContentsMargins(0, 2, 0, 0);
        footRow->setSpacing(4);

        QToolButton *btnLocal = new QToolButton(this);
        btnLocal->setObjectName("sessionToolBtn");
        btnLocal->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        btnLocal->setIcon(QIcon("../private/skins/black/console.png"));
        btnLocal->setText(tr("Local"));
        btnLocal->setToolTip(tr("Open local shell (Alt+L) — click arrow for PowerShell / CMD / WSL"));
        btnLocal->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        btnLocal->setMinimumHeight(24);
        btnLocal->setPopupMode(QToolButton::MenuButtonPopup);
        QMenu *localMenu = new QMenu(btnLocal);
        QObject::connect(localMenu, &QMenu::aboutToShow, this, [=]() {
            localMenu->clear();
            QList<QWoUtils::LocalShellProfile> shells = QWoUtils::availableLocalShells(false);
            bool hasShell = false;
            bool hasWsl = false;
            for(const QWoUtils::LocalShellProfile &p : shells) {
                if(p.category == "shell") {
                    hasShell = true;
                    localMenu->addAction(QIcon("../private/skins/black/console.png"), p.name, this, [=]() {
                        emit openLocalShellWithCommandRequested(p.command, p.name);
                    });
                }
            }
            for(const QWoUtils::LocalShellProfile &p : shells) {
                if(p.category == "wsl") {
                    if(!hasWsl && hasShell) {
                        localMenu->addSeparator();
                    }
                    hasWsl = true;
                    localMenu->addAction(QIcon("../private/skins/black/console.png"), p.name, this, [=]() {
                        emit openLocalShellWithCommandRequested(p.command, p.name);
                    });
                }
            }
            localMenu->addSeparator();
            localMenu->addAction(QIcon("../private/skins/black/reload.png"), tr("Refresh Local Shells / WSL"), this, [=]() {
                QWoUtils::availableLocalShells(true);
            });
        });
        btnLocal->setMenu(localMenu);

        QToolButton *btnSerial = new QToolButton(this);
        btnSerial->setObjectName("sessionToolBtn");
        btnSerial->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        btnSerial->setIcon(QIcon("../private/skins/black/serialport.png"));
        btnSerial->setText(tr("Serial"));
        btnSerial->setToolTip(tr("Open serialport session"));
        btnSerial->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        btnSerial->setMinimumHeight(24);

        footRow->addWidget(btnLocal);
        footRow->addWidget(btnSerial);
        layout->addLayout(footRow);

        QObject::connect(btnLocal, SIGNAL(clicked()), this, SIGNAL(openLocalShellRequested()));
        QObject::connect(btnSerial, SIGNAL(clicked()), this, SIGNAL(openSerialPortRequested()));
    }

    rebuildFavoritesList();
    rebuildRecentList();
}

void QWoSessionList::refreshList()
{
    QWoSshConf::instance()->refresh();
    m_listModel->refreshList();
    m_treeModel->refreshList();
    tryToRestoreSessionsExpandState();
    rebuildFavoritesList();
    rebuildRecentList();
}

void QWoSessionList::rebuildFavoritesList()
{
    if(m_favList == nullptr) {
        return;
    }
    m_favList->clear();
    QStringList favs = QWoSetting::favoriteSessions();
    for(int i = 0; i < favs.size(); ++i) {
        QString name = favs.at(i);
        HostInfo hi = QWoSshConf::instance()->find(name);
        if(!hi.isValid()) {
            continue;
        }
        int openType = QWoQuickConnectWidget::hostTypeToOpenType(hi.type);
        QString label = hi.name;
        if(m_activeTargets.contains(hi.name)) {
            label.append(tr(" [Active]"));
        }
        QListWidgetItem *item = new QListWidgetItem(QIcon(QWoQuickConnectWidget::protocolIconPath(openType)), label, m_favList);
        item->setToolTip(QString("%1 (%2:%3)").arg(hi.name, hi.host).arg(hi.port));
        item->setData(Qt::UserRole + 1, hi.name);
        item->setData(Qt::UserRole + 2, openType);
    }
}

void QWoSessionList::rebuildRecentList()
{
    if(m_recentList == nullptr) {
        return;
    }
    m_recentList->clear();

    if(m_recentHistory) {
        QList<QWoRecentHistory::RecentHistoryData> list = m_recentHistory->recentList();
        for(int i = 0; i < list.size(); ++i) {
            const QWoRecentHistory::RecentHistoryData &rhd = list.at(i);
            HostInfo hi = QWoSshConf::instance()->find(rhd.name);
            if(!hi.isValid()) {
                continue;
            }
            QListWidgetItem *item = new QListWidgetItem(
                QIcon(QWoQuickConnectWidget::protocolIconPath(rhd.type)), rhd.name, m_recentList);
            item->setToolTip(QString("%1@%2:%3").arg(hi.user, hi.host).arg(hi.port));
            item->setData(Qt::UserRole + 1, QStringLiteral("saved"));
            item->setData(Qt::UserRole + 2, rhd.name);
            item->setData(Qt::UserRole + 3, rhd.type);
        }
    }

    QVariantList quickList = QWoSetting::quickConnectHistory();
    for(int i = 0; i < quickList.size(); ++i) {
        QVariantMap entry = quickList.at(i).toMap();
        int openType = entry.value("openType", EOT_SSH).toInt();
        QString display = entry.value("display").toString();
        if(display.isEmpty()) {
            display = QString("[%1] %2").arg(QWoQuickConnectWidget::protocolLabel(openType),
                                             entry.value("host").toString());
        }
        QListWidgetItem *item = new QListWidgetItem(
            QIcon(QWoQuickConnectWidget::protocolIconPath(openType)), display, m_recentList);
        item->setToolTip(tr("Quick Connect History"));
        item->setData(Qt::UserRole + 1, QStringLiteral("quick"));
        item->setData(Qt::UserRole + 2, entry);
    }
}

void QWoSessionList::tryToConnect(const HostInfo &hi)
{
    qDebug() << "server:" << hi.name;
    switch (hi.type) {
    case SshWithSftp:
        emit readyToConnect(hi.name, EOT_SSH);
        break;
    case SftpOnly:
        emit readyToConnect(hi.name, EOT_SFTP);
        break;
    case Telnet:
        emit readyToConnect(hi.name, EOT_TELNET);
        break;
    case RLogin:
        emit readyToConnect(hi.name, EOT_RLOGIN);
        break;
    case Mstsc:
        emit readyToConnect(hi.name, EOT_MSTSC);
        break;
    case Vnc:
        emit readyToConnect(hi.name, EOT_VNC);
        break;
    case WebBrowser:
        emit readyToConnect(hi.name, EOT_WEB);
        break;
    case SerialPort:
        emit readyToConnect(hi.name, EOT_SERIALPORT);
        break;
    default:
        break;
    }
}

QList<HostInfo> QWoSessionList::selectedHosts() const
{
    QList<HostInfo> result;
    if(m_tree == nullptr || m_tree->selectionModel() == nullptr) {
        return result;
    }
    QModelIndexList rows = m_tree->selectionModel()->selectedRows();
    for(int i = 0; i < rows.size(); ++i) {
        QVariant v = rows.at(i).data(ROLE_HOSTINFO);
        if(v.isValid()) {
            HostInfo hi = v.value<HostInfo>();
            if(hi.isValid()) {
                result.append(hi);
            }
        }
    }
    return result;
}

QString QWoSessionList::currentSelectedGroup() const
{
    if(m_tree == nullptr) {
        return QString();
    }
    QModelIndex idx = m_tree->currentIndex();
    if(!idx.isValid()) {
        return QString();
    }
    QVariant grpVar = idx.data(ROLE_GROUP);
    if(grpVar.isValid()) {
        return grpVar.value<GroupInfo>().name;
    }
    QVariant hostVar = idx.data(ROLE_HOSTINFO);
    if(hostVar.isValid()) {
        return hostVar.value<HostInfo>().group;
    }
    return QString();
}

void QWoSessionList::onReloadSessionList()
{
    refreshList();
}

void QWoSessionList::onEditTextChanged(const QString &txt)
{
    QStringList sets = txt.split(' ');
    for(QStringList::iterator iter = sets.begin(); iter != sets.end(); ) {
        if(*iter == "") {
            iter = sets.erase(iter);
        }else{
            iter++;
        }
    }

    QRegExp regex(sets.join(".*"), Qt::CaseInsensitive);
    regex.setPatternSyntax(QRegExp::RegExp2);
    m_proxyModel->setFilterRegExp(regex);
    m_proxyModel->setFilterRole(ROLE_REFILTER);
    QModelIndex idx = m_proxyModel->index(0, 0);
    if(idx.isValid()) {
        m_tree->clearSelection();
        m_tree->setCurrentIndex(idx);
    }
    if(txt.isEmpty() && m_proxyModel->protocolFilter() == All) {
        restoreSessionsExpandState();
    }else{
        QMetaObject::invokeMethod(m_tree, "expandAll", Qt::QueuedConnection);
    }
}

void QWoSessionList::onProtocolFilterChanged(int idx)
{
    int hostType = m_comboProtocol->itemData(idx).toInt();
    m_proxyModel->setProtocolFilter(hostType);
    if(hostType != All || !m_input->text().isEmpty()) {
        QMetaObject::invokeMethod(m_tree, "expandAll", Qt::QueuedConnection);
    }else{
        restoreSessionsExpandState();
    }
}

void QWoSessionList::onSubTabChanged(int idx)
{
    if(idx == 1) {
        rebuildFavoritesList();
    }else if(idx == 2) {
        rebuildRecentList();
    }
}

void QWoSessionList::onListItemDoubleClicked(const QModelIndex &item)
{
    HostInfo hi = item.data(ROLE_HOSTINFO).value<HostInfo>();
    if(!hi.isValid()) {
        return;
    }
    tryToConnect(hi);
}

void QWoSessionList::onListCurrentItemChanged(const QModelIndex &item)
{
    HostInfo hi = item.data(ROLE_HOSTINFO).value<HostInfo>();
    if(!hi.isValid()) {
        QVariant grp = item.data(ROLE_GROUP);
        if(grp.isValid()) {
            const GroupInfo &gi = grp.value<GroupInfo>();
            m_info->setPlainText(QString("%1 : %2").arg(tr("Group"), gi.name));
        }
        return;
    }
    QString info;
    info.append(QString("%1 : %2\r\n").arg(tr("Name"), hi.name));
    info.append(QString("%1 : %2:%3").arg(tr("Host"), hi.host).arg(hi.port));
    if(!hi.user.isEmpty()) {
        info.append(QString(" (%1)").arg(hi.user));
    }
    info.append("\r\n");
    info.append(QString("%1 : %2 | %3 : %4\r\n")
                .arg(tr("Protocol"), QWoQuickConnectWidget::protocolLabel(QWoQuickConnectWidget::hostTypeToOpenType(hi.type)),
                     tr("Group"), hi.group));
    if(m_activeTargets.contains(hi.name)) {
        info.append(QString("%1 : %2\r\n").arg(tr("Status"), tr("Connected")));
    }
    if(!hi.memo.isEmpty()) {
        info.append(QString("%1 : %2").arg(tr("Memo"), hi.memo));
    }
    m_info->setPlainText(info.trimmed());
}

void QWoSessionList::onListReturnKeyPressed()
{
    QModelIndex idx = m_tree->currentIndex();
    onListItemDoubleClicked(idx);
}

void QWoSessionList::onEditReturnPressed()
{
    int cnt = m_proxyModel->rowCount();
    if(cnt <= 0) {
        // If user typed a quick URI/host that matched no saved session, offer Quick Connect!
        QString txt = m_input->text().trimmed();
        HostInfo hi;
        int openType = EOT_SSH;
        if(!txt.isEmpty() && QWoQuickConnectWidget::parseQuickUri(txt, hi, openType)) {
            emit openQuickConnectRequested(txt);
        }
        return;
    }
    QModelIndex idx = m_tree->currentIndex();
    onListItemDoubleClicked(idx);
}

void QWoSessionList::onListViewItemOpenSsh()
{
    QList<HostInfo> hosts = selectedHosts();
    if(!hosts.isEmpty()) {
        emit readyToConnect(hosts.first().name, EOT_SSH);
    }
}

void QWoSessionList::onListViewItemOpenSftp()
{
    QList<HostInfo> hosts = selectedHosts();
    if(!hosts.isEmpty()) {
        emit readyToConnect(hosts.first().name, EOT_SFTP);
    }
}

void QWoSessionList::onListViewItemOpenTelnet()
{
    QList<HostInfo> hosts = selectedHosts();
    if(!hosts.isEmpty()) {
        emit readyToConnect(hosts.first().name, EOT_TELNET);
    }
}

void QWoSessionList::onListViewItemOpenRLogin()
{
    QList<HostInfo> hosts = selectedHosts();
    if(!hosts.isEmpty()) {
        emit readyToConnect(hosts.first().name, EOT_RLOGIN);
    }
}

void QWoSessionList::onListViewItemOpenMstsc()
{
    QList<HostInfo> hosts = selectedHosts();
    if(!hosts.isEmpty()) {
        emit readyToConnect(hosts.first().name, EOT_MSTSC);
    }
}

void QWoSessionList::onListViewItemOpenVnc()
{
    QList<HostInfo> hosts = selectedHosts();
    if(!hosts.isEmpty()) {
        emit readyToConnect(hosts.first().name, EOT_VNC);
    }
}

void QWoSessionList::onListViewItemOpenSerialPort()
{
    const QList<HostInfo> hosts = selectedHosts();
    if(!hosts.isEmpty() && hosts.first().type == SerialPort) {
        tryToConnect(hosts.first());
    }
}

void QWoSessionList::onListViewItemReload()
{
    refreshList();
}

void QWoSessionList::onListViewItemModify()
{
    QModelIndex idx = m_tree->currentIndex();
    if(!idx.isValid()) {
        return;
    }
    QVariant group = idx.data(ROLE_GROUP);
    if(group.isValid()) {
        const GroupInfo& gi = group.value<GroupInfo>();
        QWoGroupInputDialog dlg(gi.name, gi.order, this);
        QPointer<QWoGroupInputDialog> dlgPtr(&dlg);
        QObject::connect(&dlg, &QWoGroupInputDialog::apply, this, [&](const QString& name, int order) {
            if(gi.name != name) {
                QWoSshConf::instance()->updateGroup(gi.name, order);
                QWoSshConf::instance()->renameGroup(name, gi.name);
                QWoSshConf::instance()->renameServerGroup(name, gi.name);
            }else{
                QWoSshConf::instance()->updateGroup(name, order);
            }
            if(dlgPtr) {
                dlgPtr->done(QDialog::Accepted);
            }
        });
        if(dlg.exec() < QDialog::Accepted) {
            return;
        }
    }else{
        const HostInfo& hi = idx.data(ROLE_HOSTINFO).value<HostInfo>();
        if(!hi.isValid()) {
            return;
        }
        QWoSessionProperty dlg(this);
        if(!dlg.setSession(hi.name)) {
            return;
        }
        QObject::connect(&dlg, SIGNAL(readyToConnect(QString,int)), this, SIGNAL(readyToConnect(QString,int)));
        if(dlg.exec() < QDialog::Accepted) {
            return;
        }
        scrollToSession(dlg.lastSaveName());
    }
    refreshList();
}

void QWoSessionList::onListViewItemAdd()
{
    QWoSessionProperty dlg(this);
    QString grp = currentSelectedGroup();
    if(!grp.isEmpty()) {
        dlg.setGroup(grp);
    }
    QObject::connect(&dlg, SIGNAL(readyToConnect(QString,int)), this, SIGNAL(readyToConnect(QString,int)));
    dlg.exec();
    refreshList();
    scrollToSession(dlg.lastSaveName());
}

void QWoSessionList::onListViewItemAddGroup()
{
    QWoGroupInputDialog dlg(QString(), 0, this);
    QStringList names = QWoSshConf::instance()->groupNameList();
    QPointer<QWoGroupInputDialog> dlgPtr(&dlg);
    QObject::connect(&dlg, &QWoGroupInputDialog::apply, this, [=](const QString& name, int order) {
        if(names.contains(name)) {
            QKxMessageBox::information(dlgPtr, tr("Parameter error"), tr("The group name already exists."));
            return;
        }
        QWoSshConf::instance()->updateGroup(name, order);
        if(dlgPtr) {
            dlgPtr->accept();
        }
    });
    if(dlg.exec() == QDialog::Accepted) {
        refreshList();
    }
}

void QWoSessionList::onListViewItemCopy()
{
    QModelIndex idx = m_tree->currentIndex();
    if(!idx.isValid()) {
        return;
    }
    HostInfo hi = idx.data(ROLE_HOSTINFO).value<HostInfo>();
    if(!hi.isValid()) {
        return;
    }
    hi.name.append(".Copy");
    if(!QWoSshConf::instance()->exists(hi.name)) {
        QWoSshConf::instance()->append(hi);
        QMetaObject::invokeMethod(this, "sessionEditLater", Qt::QueuedConnection, Q_ARG(QString, hi.name));
        return;
    }

    for(int i = 2; i < 100; i++) {
        QString name = QString("%1%2").arg(hi.name).arg(i);
        if(QWoSshConf::instance()->exists(name)) {
            continue;
        }
        hi.name = name;
        QWoSshConf::instance()->append(hi);
        QMetaObject::invokeMethod(this, "sessionEditLater", Qt::QueuedConnection, Q_ARG(QString, hi.name));
        return;
    }
}

void QWoSessionList::onListViewItemCopyAddress()
{
    QList<HostInfo> hosts = selectedHosts();
    if(hosts.isEmpty()) {
        return;
    }
    QClipboard *clip = QGuiApplication::clipboard();
    clip->setText(hosts.first().host);
}

void QWoSessionList::onListViewItemDelete()
{
    QItemSelectionModel *model = m_tree->selectionModel();
    if(model == nullptr) {
        return;
    }
    QModelIndexList idxs = model->selectedRows();
    if(idxs.isEmpty()) {
        return;
    }
    QMessageBox::StandardButton btn = QKxMessageBox::warning(
        this, tr("Delete"), tr("Delete all selected item(s)?"), QMessageBox::Ok | QMessageBox::No);
    if(btn == QMessageBox::No) {
        return;
    }
    QStringList favs = QWoSetting::favoriteSessions();
    bool favChanged = false;
    for(int i = 0; i < idxs.length(); i++) {
        QModelIndex idx = idxs.at(i);
        QVariant group = idx.data(ROLE_GROUP);
        if(group.isValid()) {
            const GroupInfo& gi = group.value<GroupInfo>();
            const QList<HostInfo> allHosts = QWoSshConf::instance()->hostList();
            for(int h = 0; h < allHosts.size(); ++h) {
                if(allHosts.at(h).group == gi.name && favs.removeAll(allHosts.at(h).name) > 0) {
                    favChanged = true;
                }
            }
            QWoSshConf::instance()->removeServerByGroup(gi.name);
            QWoSshConf::instance()->removeGroup(gi.name);
        }else{
            QVariant hv = idx.data(ROLE_HOSTINFO);
            QString name = hv.isValid() ? hv.value<HostInfo>().name : idx.data().toString();
            QWoSshConf::instance()->removeServer(name);
            if(favs.removeAll(name) > 0) {
                favChanged = true;
            }
        }
    }
    if(favChanged) {
        QWoSetting::setFavoriteSessions(favs);
    }
    refreshList();
}

void QWoSessionList::onListViewItemToggleFavorite()
{
    QList<HostInfo> hosts = selectedHosts();
    for(int i = 0; i < hosts.size(); ++i) {
        QWoSetting::toggleFavoriteSession(hosts.at(i).name);
    }
    rebuildFavoritesList();
}

void QWoSessionList::onListViewItemOpenDifferentTabs()
{
    QList<HostInfo> hosts = selectedHosts();
    if(hosts.isEmpty()) {
        return;
    }
    QStringList targets;
    for(int i = 0; i < hosts.size(); ++i) {
        targets.append(hosts.at(i).name);
    }
    emit readyToConnectBatch(targets, false);
}

void QWoSessionList::onListViewItemOpenSameTabSplit()
{
    QList<HostInfo> hosts = selectedHosts();
    if(hosts.isEmpty()) {
        return;
    }
    if(hosts.size() > 6) {
        QKxMessageBox::information(this, tr("Info"), tr("Cannot open more than 6 sessions in the same split tab."));
        return;
    }
    QStringList targets;
    for(int i = 0; i < hosts.size(); ++i) {
        targets.append(hosts.at(i).name);
    }
    emit readyToConnectBatch(targets, true);
}

void QWoSessionList::onListViewItemActivateTab()
{
    QList<HostInfo> hosts = selectedHosts();
    if(!hosts.isEmpty()) {
        emit activateSessionTabRequested(hosts.first().name);
    }
}

void QWoSessionList::onListViewGroupLayout()
{
    if(m_model == m_listModel) {
        m_btnModel->setIcon(QIcon("../private/skins/black/tree.png"));
        m_proxyModel->setSourceModel(m_treeModel);
        m_model = m_treeModel;
        QWoSetting::setListModel("docker", false);
        tryToRestoreSessionsExpandState();
    }else{
        m_btnModel->setIcon(QIcon("../private/skins/black/list.png"));
        m_proxyModel->setSourceModel(m_listModel);
        m_model = m_listModel;
        QWoSetting::setListModel("docker", true);
    }
}

void QWoSessionList::onExpandAllClicked()
{
    if(m_model == m_treeModel) {
        m_tree->expandAll();
        saveSessionsExpandState();
    }
}

void QWoSessionList::onCollapseAllClicked()
{
    if(m_model == m_treeModel) {
        m_tree->collapseAll();
        saveSessionsExpandState();
    }
}

void QWoSessionList::onQuickConnectButtonClicked()
{
    emit openQuickConnectRequested(QString());
}

void QWoSessionList::onToggleDetailsClicked(bool checked)
{
    m_info->setVisible(checked);
    m_btnDetailsToggle->setIcon(QIcon(checked ? "../private/skins/black/down.png" : "../private/skins/black/right.png"));
    QWoSetting::setValue("sessionList/showDetails", checked);
}

void QWoSessionList::onFavoriteItemDoubleClicked(QListWidgetItem *item)
{
    if(item == nullptr) {
        return;
    }
    QString name = item->data(Qt::UserRole + 1).toString();
    int openType = item->data(Qt::UserRole + 2).toInt();
    if(!name.isEmpty()) {
        emit readyToConnect(name, openType);
    }
}

void QWoSessionList::onFavoriteContextMenu(const QPoint &pos)
{
    QListWidgetItem *item = m_favList->itemAt(pos);
    if(item == nullptr) {
        return;
    }
    QString name = item->data(Qt::UserRole + 1).toString();
    int openType = item->data(Qt::UserRole + 2).toInt();
    HostInfo hi = QWoSshConf::instance()->find(name);

    QMenu menu(this);
    menu.addAction(QIcon(QWoQuickConnectWidget::protocolIconPath(openType)), tr("Connect"), this, [=]() {
        emit readyToConnect(name, openType);
    });
    if(hi.type == SshWithSftp) {
        menu.addAction(QIcon("../private/skins/black/sftp.png"), tr("Open SFTP"), this, [=]() {
            emit readyToConnect(name, EOT_SFTP);
        });
    }
    if(m_activeTargets.contains(name)) {
        menu.addAction(QIcon("../private/skins/black/select.png"), tr("Switch to Active Tab"), this, [=]() {
            emit activateSessionTabRequested(name);
        });
    }
    menu.addSeparator();
    menu.addAction(QIcon("../private/skins/black/edit.png"), tr("Edit"), this, [=]() {
        QWoSessionProperty dlg(this);
        if(dlg.setSession(name)) {
            QObject::connect(&dlg, SIGNAL(readyToConnect(QString,int)), this, SIGNAL(readyToConnect(QString,int)));
            dlg.exec();
            refreshList();
        }
    });
    menu.addAction(QIcon("../private/skins/black/mark.png"), tr("Remove from Favorites"), this, [=]() {
        QWoSetting::toggleFavoriteSession(name);
        rebuildFavoritesList();
    });
    menu.exec(m_favList->viewport()->mapToGlobal(pos));
}

void QWoSessionList::onRecentItemDoubleClicked(QListWidgetItem *item)
{
    if(item == nullptr) {
        return;
    }
    QString kind = item->data(Qt::UserRole + 1).toString();
    if(kind == "saved") {
        QString name = item->data(Qt::UserRole + 2).toString();
        int openType = item->data(Qt::UserRole + 3).toInt();
        emit readyToConnect(name, openType);
    }else if(kind == "quick") {
        QVariantMap entry = item->data(Qt::UserRole + 2).toMap();
        int openType = entry.value("openType", EOT_SSH).toInt();
        if(openType == EOT_PTY) {
            emit openLocalShellRequested();
            return;
        }
        if(openType == EOT_SERIALPORT) {
            QString portName = entry.value("serialPort").toString();
            if(entry.contains("baudRate")) {
                QWoSetting::setValue("serialPort/baudRate", entry.value("baudRate").toString());
            }
            emit openSerialPortRequested(portName);
            return;
        }
        HostInfo hi;
        hi.type = QWoQuickConnectWidget::openTypeToHostType(openType);
        hi.host = entry.value("host").toString();
        hi.port = entry.value("port", QWoQuickConnectWidget::defaultPortForType(openType)).toInt();
        hi.user = entry.value("user").toString();
        hi.identityFile = entry.value("identityFile").toString();
        hi.proxyJump = entry.value("proxyJump").toString();
        hi.name = hi.user.isEmpty() ? QString("%1:%2").arg(hi.host).arg(hi.port)
                                    : QString("%1@%2:%3").arg(hi.user, hi.host).arg(hi.port);
        QString tempName = QWoSshConf::instance()->registerTempHost(hi);
        emit readyToConnect(tempName, openType);
    }
}

void QWoSessionList::onRecentContextMenu(const QPoint &pos)
{
    QListWidgetItem *item = m_recentList->itemAt(pos);
    if(item == nullptr) {
        return;
    }
    QString kind = item->data(Qt::UserRole + 1).toString();
    QMenu menu(this);
    menu.addAction(QIcon("../private/skins/black/connect.png"), tr("Connect"), this, [=]() {
        onRecentItemDoubleClicked(item);
    });
    if(kind == "quick") {
        QVariantMap entry = item->data(Qt::UserRole + 2).toMap();
        int openType = entry.value("openType", EOT_SSH).toInt();
        if(openType != EOT_PTY && openType != EOT_SERIALPORT) {
            menu.addAction(QIcon("../private/skins/black/save.png"), tr("Save as Session..."), this, [=]() {
                HostInfo hi;
                hi.type = QWoQuickConnectWidget::openTypeToHostType(openType);
                hi.host = entry.value("host").toString();
                hi.port = entry.value("port", QWoQuickConnectWidget::defaultPortForType(openType)).toInt();
                hi.user = entry.value("user").toString();
                hi.identityFile = entry.value("identityFile").toString();
                hi.proxyJump = entry.value("proxyJump").toString();
                hi.name = hi.user.isEmpty() ? hi.host : QString("%1@%2").arg(hi.user, hi.host);
                QWoSessionProperty dlg(this);
                dlg.setHostInfo(hi, true);
                QObject::connect(&dlg, SIGNAL(readyToConnect(QString,int)), this, SIGNAL(readyToConnect(QString,int)));
                int ret = dlg.exec();
                if(ret == QWoSessionProperty::Save || ret == QWoSessionProperty::Connect) {
                    refreshList();
                }
            });
        }
    }
    menu.addSeparator();
    menu.addAction(QIcon("../private/skins/black/removeall.png"), tr("Clear History"), this, SLOT(onClearRecentClicked()));
    menu.exec(m_recentList->viewport()->mapToGlobal(pos));
}

void QWoSessionList::onClearRecentClicked()
{
    if(m_recentHistory) {
        m_recentHistory->clearAll();
    }
    QWoSetting::clearQuickConnectHistory();
    rebuildRecentList();
}

void QWoSessionList::onDataReset()
{
    rebuildFavoritesList();
    rebuildRecentList();
}

void QWoSessionList::onRecentHistoryChanged()
{
    rebuildRecentList();
}

bool QWoSessionList::handleListViewContextMenu(QContextMenuEvent *ev)
{
    QItemSelectionModel *model = m_tree->selectionModel();
    QModelIndexList idxs = model->selectedRows();
    QList<HostInfo> hosts = selectedHosts();

    QMenu menu(this);
    m_menu = &menu;

    if(idxs.isEmpty()) {
        menu.addAction(QIcon("../private/skins/black/add2.png"), tr("New Session"), this, SLOT(onListViewItemAdd()));
        menu.addAction(QIcon("../private/skins/black/mkdir.png"), tr("New Group"), this, SLOT(onListViewItemAddGroup()));
        menu.addAction(QIcon("../private/skins/black/connect.png"), tr("Quick Connect..."), this, SLOT(onQuickConnectButtonClicked()));
        menu.addSeparator();
        menu.addAction(QIcon("../private/skins/black/reload.png"), tr("ReloadAll"), this, SLOT(onListViewItemReload()));
    }else if(idxs.length() == 1) {
        QModelIndex idx = idxs.at(0);
        QVariant groupVar = idx.data(ROLE_GROUP);
        if(groupVar.isValid()) {
            const GroupInfo gi = groupVar.value<GroupInfo>();
            const QString gName = gi.name;
            const QStringList allGroups = QWoSshConf::instance()->groupNameList();
            const int gIdx = allGroups.indexOf(gName);
            const bool canMoveUp = (gIdx > 0);
            const bool canMoveDown = (gIdx >= 0 && gIdx + 1 < allGroups.size());

            menu.addAction(QIcon("../private/skins/black/add2.png"), tr("New Session in Group"), this, SLOT(onListViewItemAdd()));
            menu.addAction(QIcon("../private/skins/black/mkdir.png"), tr("New Group"), this, SLOT(onListViewItemAddGroup()));
            menu.addSeparator();
            QAction *actUp = menu.addAction(tr("Move Group Up"), this, [this, gName]() {
                if(QWoSshConf::instance()->moveGroupStep(gName, -1)) {
                    m_treeModel->refreshList();
                }
            });
            actUp->setEnabled(canMoveUp);
            QAction *actDown = menu.addAction(tr("Move Group Down"), this, [this, gName]() {
                if(QWoSshConf::instance()->moveGroupStep(gName, 1)) {
                    m_treeModel->refreshList();
                }
            });
            actDown->setEnabled(canMoveDown);
            QAction *actTop = menu.addAction(tr("Move Group to Top"), this, [this, gName]() {
                if(QWoSshConf::instance()->moveGroupStep(gName, -1000000)) {
                    m_treeModel->refreshList();
                }
            });
            actTop->setEnabled(canMoveUp);
            QAction *actBottom = menu.addAction(tr("Move Group to Bottom"), this, [this, gName]() {
                if(QWoSshConf::instance()->moveGroupStep(gName, 1000000)) {
                    m_treeModel->refreshList();
                }
            });
            actBottom->setEnabled(canMoveDown);
            menu.addSeparator();
            menu.addAction(QIcon("../private/skins/black/edit.png"), tr("Rename / Edit Group"), this, SLOT(onListViewItemModify()));
            menu.addAction(QIcon("../private/skins/black/delete.png"), tr("Delete Group"), this, SLOT(onListViewItemDelete()));
        }else{
            HostInfo hi = idx.data(ROLE_HOSTINFO).value<HostInfo>();
            if(hi.type == SshWithSftp) {
                menu.addAction(QIcon("../private/skins/black/ssh2.png"), tr("SshConnect"), this, SLOT(onListViewItemOpenSsh()));
            }
            if(hi.type == SshWithSftp || hi.type == SftpOnly) {
                menu.addAction(QIcon("../private/skins/black/sftp.png"), tr("SftpConnect"), this, SLOT(onListViewItemOpenSftp()));
            }
            if(hi.type == Telnet) {
                menu.addAction(QIcon("../private/skins/black/telnet.png"), tr("TelnetConnect"), this, SLOT(onListViewItemOpenTelnet()));
            }
            if(hi.type == RLogin) {
                menu.addAction(QIcon("../private/skins/black/rlogin.png"), tr("RLoginConnect"), this, SLOT(onListViewItemOpenRLogin()));
            }
            if(hi.type == Mstsc) {
                menu.addAction(QIcon("../private/skins/black/mstsc2.png"), tr("MstscConnect"), this, SLOT(onListViewItemOpenMstsc()));
            }
            if(hi.type == Vnc) {
                menu.addAction(QIcon("../private/skins/black/vnc2.png"), tr("VncConnect"), this, SLOT(onListViewItemOpenVnc()));
            }
            if(hi.type == WebBrowser) {
                const QString webTarget = hi.name;
                menu.addAction(QIcon("../private/skins/black/link.png"), tr("Open in Browser"), this, [this, webTarget]() {
                    emit readyToConnect(webTarget, EOT_WEB);
                });
            }
            if(hi.type == SerialPort) {
                menu.addAction(QIcon("../private/skins/black/serialport.png"), tr("SerialConnect"), this, SLOT(onListViewItemOpenSerialPort()));
            }
            if(hi.isValid() && m_activeTargets.contains(hi.name)) {
                menu.addAction(QIcon("../private/skins/black/select.png"), tr("Switch to Active Tab"), this, SLOT(onListViewItemActivateTab()));
            }
            menu.addSeparator();
            if(hi.isValid()) {
                bool isFav = QWoSetting::isFavoriteSession(hi.name);
                menu.addAction(QIcon("../private/skins/black/mark.png"),
                               isFav ? tr("Remove from Favorites") : tr("Add to Favorites"),
                               this, SLOT(onListViewItemToggleFavorite()));

                QMenu *moveMenu = menu.addMenu(QIcon("../private/skins/black/folder.png"), tr("Move to Group"));
                QStringList groups = QWoSshConf::instance()->groupNameList();
                for(int g = 0; g < groups.size(); ++g) {
                    QString gName = groups.at(g);
                    QAction *act = moveMenu->addAction(gName);
                    act->setCheckable(true);
                    act->setChecked(hi.group == gName);
                    QObject::connect(act, &QAction::triggered, this, [=]() {
                        QWoSshConf::instance()->moveServerToGroup(hi.name, gName);
                        refreshList();
                    });
                }
                menu.addAction(QIcon("../private/skins/black/copy.png"), tr("Copy Host Address"), this, SLOT(onListViewItemCopyAddress()));
                menu.addAction(QIcon("../private/skins/black/ftp.png"), tr("Copy"), this, SLOT(onListViewItemCopy()));
            }
            menu.addAction(QIcon("../private/skins/black/palette.png"), tr("Edit"), this, SLOT(onListViewItemModify()));
            menu.addAction(QIcon("../private/skins/black/delete.png"), tr("Delete"), this, SLOT(onListViewItemDelete()));
        }
    }else{
        if(!hosts.isEmpty()) {
            menu.addAction(QIcon("../private/skins/black/connect.png"),
                           tr("Open %1 Sessions in New Tabs").arg(hosts.size()),
                           this, SLOT(onListViewItemOpenDifferentTabs()));
            menu.addAction(QIcon("../private/skins/black/merge.png"),
                           tr("Open %1 Sessions in Same Tab (Split)").arg(hosts.size()),
                           this, SLOT(onListViewItemOpenSameTabSplit()));
            menu.addSeparator();
            menu.addAction(QIcon("../private/skins/black/mark.png"), tr("Toggle Favorites"), this, SLOT(onListViewItemToggleFavorite()));
            QMenu *moveMenu = menu.addMenu(QIcon("../private/skins/black/folder.png"), tr("Move Selected to Group"));
            QStringList groups = QWoSshConf::instance()->groupNameList();
            for(int g = 0; g < groups.size(); ++g) {
                QString gName = groups.at(g);
                QAction *act = moveMenu->addAction(gName);
                QObject::connect(act, &QAction::triggered, this, [=]() {
                    for(int k = 0; k < hosts.size(); ++k) {
                        QWoSshConf::instance()->moveServerToGroup(hosts.at(k).name, gName);
                    }
                    refreshList();
                });
            }
            menu.addSeparator();
        }
        menu.addAction(QIcon("../private/skins/black/delete.png"), tr("Delete"), this, SLOT(onListViewItemDelete()));
    }

    menu.addSeparator();
    if(m_model == m_listModel) {
        menu.addAction(tr("Show tree mode"), this, SLOT(onListViewGroupLayout()));
    }else{
        menu.addAction(tr("Show list mode"), this, SLOT(onListViewGroupLayout()));
        menu.addAction(tr("Expand All"), this, SLOT(onExpandAllClicked()));
        menu.addAction(tr("Collapse All"), this, SLOT(onCollapseAllClicked()));
    }

    m_menu->exec(ev->globalPos());
    return true;
}

void QWoSessionList::tryToRestoreSessionsExpandState()
{
    QString txt = m_input->text();
    if(txt.isEmpty() && m_proxyModel->protocolFilter() == All && m_model == m_treeModel) {
        restoreSessionsExpandState();
    }else{
        QPointer<QWoSessionList> that = this;
        QTimer::singleShot(100, this, [=]() {
            if(that == nullptr) {
                return;
            }
            onEditTextChanged(txt);
        });
    }
}

void QWoSessionList::restoreSessionsExpandState()
{
    QPointer<QWoSessionList> that = this;
    QTimer::singleShot(100, this, [=]() {
        if(that == nullptr || m_tree == nullptr) {
            return;
        }
        QAbstractItemModel *model = m_tree->model();
        if(model == nullptr) {
            return;
        }
        QStringList expands = QWoSetting::sessionsGroupExpand("docker");
        for(int i = 0; i < model->rowCount(); i++) {
            QModelIndex idx = model->index(i, 0);
            QVariant v = idx.data(ROLE_GROUP);
            if(!v.isValid()) {
                continue;
            }
            const GroupInfo& gi = v.value<GroupInfo>();
            if(expands.contains(gi.name)) {
                m_tree->expand(idx);
            }else{
                m_tree->collapse(idx);
            }
        }
    });
}

void QWoSessionList::saveSessionsExpandState()
{
    QPointer<QWoSessionList> that = this;
    QTimer::singleShot(100, this, [=]() {
        if(that == nullptr || m_tree == nullptr) {
            return;
        }
        QAbstractItemModel *model = m_tree->model();
        if(model == nullptr) {
            return;
        }
        QStringList expands;
        for(int i = 0; i < model->rowCount(); i++) {
            QModelIndex idx = model->index(i, 0);
            QVariant v = idx.data(ROLE_GROUP);
            if(!v.isValid()) {
                continue;
            }
            const GroupInfo& gi = v.value<GroupInfo>();
            if(m_tree->isExpanded(idx)) {
                expands.append(gi.name);
            }
        }
        QWoSetting::setSessionsGroupExpand("docker", expands);
    });
}

void QWoSessionList::handleFilterInputKeyEvent(QKeyEvent *ke)
{
    int key = ke->key();

    if(key == Qt::Key_Escape) {
        m_input->clear();
    }else if(key == Qt::Key_Up) {
        QModelIndex idx = prev(m_tree->currentIndex());
        if(idx.isValid()) {
            m_tree->clearSelection();
            m_tree->setCurrentIndex(idx);
        }
    }else if(key == Qt::Key_Down) {
        QModelIndex idx = next(m_tree->currentIndex());
        if(idx.isValid()) {
            m_tree->clearSelection();
            m_tree->setCurrentIndex(idx);
        }
    }else if(key == Qt::Key_Right) {
        m_tree->expand(m_tree->currentIndex());
    }else if(key == Qt::Key_Left) {
        m_tree->collapse(m_tree->currentIndex());
    }else if(key == Qt::Key_Return || key == Qt::Key_Enter) {
        QModelIndex idx = m_tree->currentIndex();
        QVariant group = idx.data(ROLE_GROUP);
        if(group.isValid()) {
            if(m_tree->isExpanded(idx)) {
                m_tree->collapse(idx);
            }else{
                m_tree->expand(idx);
            }
        }
    }
}

void QWoSessionList::sessionEditLater(const QString &sessionName)
{
    QWoSessionProperty dlg(this);
    if(!dlg.setSession(sessionName)) {
        return;
    }
    scrollToSession(sessionName);
    QObject::connect(&dlg, SIGNAL(readyToConnect(QString,int)), this, SIGNAL(readyToConnect(QString,int)));
    dlg.exec();
    refreshList();
    scrollToSession(dlg.lastSaveName());
}

void QWoSessionList::scrollToSession(const QString &sessionName)
{
    if(sessionName.isEmpty()) {
        return;
    }
    QPointer<QWoSessionList> that(this);
    QTimer::singleShot(400, this, [=] {
        if(that == nullptr) {
            return;
        }
        m_proxyModel->treeWalk([=](const QModelIndex& idx) {
            QString name = idx.data(Qt::DisplayRole).toString();
            QVariant v = idx.data(ROLE_GROUP);
            if(v.isValid()) {
                return true;
            }
            QModelIndex pidx = idx.parent();
            if(m_model == m_listModel) {
                if(name == sessionName) {
                    m_tree->scrollTo(idx);
                    m_tree->clearSelection();
                    m_tree->setCurrentIndex(idx);
                    return false;
                }
            }else if(m_tree->isExpanded(pidx)) {
                if(name == sessionName) {
                    m_tree->scrollTo(idx);
                    m_tree->clearSelection();
                    m_tree->setCurrentIndex(idx);
                    return false;
                }
            }
            return true;
        });
    });
}

void QWoSessionList::closeEvent(QCloseEvent *event)
{
    emit aboutToClose(event);
    if(event->isAccepted()) {
        return;
    }
    QWidget::closeEvent(event);
}

bool QWoSessionList::eventFilter(QObject *obj, QEvent *ev)
{
    QEvent::Type t = ev->type();
    if(obj == m_tree) {
        if(t == QEvent::ContextMenu) {
            return handleListViewContextMenu(dynamic_cast<QContextMenuEvent*>(ev));
        }else if(t == QEvent::KeyPress) {
            QKeyEvent *ke = static_cast<QKeyEvent*>(ev);
            const Qt::KeyboardModifiers mods = ke->modifiers()
                & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier);
            if(ke->key() == Qt::Key_Delete && mods == Qt::NoModifier) {
                onListViewItemDelete();
                return true;
            }
        }else if(t == QEvent::Show) {
            tryToRestoreSessionsExpandState();
        }
    }else if(obj == m_input) {
        if(t == QEvent::KeyPress) {
            handleFilterInputKeyEvent((QKeyEvent*)ev);
        }
    }
    return QWidget::eventFilter(obj, ev);
}

QModelIndex QWoSessionList::first()
{
    return m_proxyModel->index(0, 0);
}

QModelIndex QWoSessionList::next(const QModelIndex &idx)
{
    if(!idx.isValid()) {
        return first();
    }
    QVariant group = idx.data(ROLE_GROUP);
    if(group.isValid()) {
        if(m_tree->isExpanded(idx)) {
            return idx.child(0, 0);
        }
    }
    QModelIndex nidx = idx.siblingAtRow(idx.row() + 1);
    if(!nidx.isValid()) {
        if(!group.isValid()) {
            QModelIndex pidx = idx.parent();
            return pidx.siblingAtRow(pidx.row() + 1);
        }
    }
    return nidx;
}

QModelIndex QWoSessionList::prev(const QModelIndex &idx)
{
    if(!idx.isValid()) {
        return first();
    }
    QVariant state = idx.data(ROLE_GROUP);
    if(state.isValid()) {
        QModelIndex gidx = idx.siblingAtRow(idx.row() - 1);
        if(m_tree->isExpanded(gidx)) {
            int cnt = m_proxyModel->rowCount(gidx);
            return gidx.child(cnt - 1, 0);
        }
        return gidx;
    }
    QModelIndex nidx = idx.siblingAtRow(idx.row() - 1);
    if(!nidx.isValid()) {
        QVariant group = idx.data(ROLE_GROUP);
        if(!group.isValid()) {
            return idx.parent();
        }
    }
    return nidx;
}
