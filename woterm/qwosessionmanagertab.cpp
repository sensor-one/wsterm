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

#include "qwosessionmanagertab.h"
#include "qwoquickconnectwidget.h"
#include "qwotreeview.h"
#include "qwohostlistmodel.h"
#include "qwohosttreemodel.h"
#include "qwosortfilterproxymodel.h"
#include "qwosshconf.h"
#include "qwosetting.h"
#include "qworecenthistory.h"
#include "qwosessionproperty.h"
#include "qwodbmigratedialog.h"
#include "qwogroupinputdialog.h"
#include "qwoidentifydialog.h"
#include "qkxmessagebox.h"
#include "qwoutils.h"

#include <QApplication>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QSplitter>
#include <QLineEdit>
#include <QComboBox>
#include <QToolButton>
#include <QPushButton>
#include <QButtonGroup>
#include <QStackedWidget>
#include <QTreeWidget>
#include <QHeaderView>
#include <QItemSelectionModel>
#include <QLabel>
#include <QFrame>
#include <QMenu>
#include <QAction>
#include <QContextMenuEvent>
#include <QKeyEvent>
#include <QClipboard>
#include <QGuiApplication>
#include <QDateTime>
#include <QTimer>
#include <QRegExp>
#include <QScrollArea>

QWoSessionManagerTab::QWoSessionManagerTab(QTabBar *tab, QWidget *parent)
    : QWoShowerWidget(tr("Sessions"), eSessionManager, parent)
    , m_tab(tab)
    , m_viewMode(0)
{
    setObjectName("sessionManagerTab");
    buildUi();

    QObject::connect(QWoSshConf::instance(), SIGNAL(dataReset()), this, SLOT(onDataReset()));
    QMetaObject::invokeMethod(this, "restoreSessionsExpandState", Qt::QueuedConnection);
}

QWoSessionManagerTab::~QWoSessionManagerTab()
{
    m_lblStatus = nullptr;
    if(m_recentHistory) {
        QObject::disconnect(m_recentHistory, SIGNAL(historyChanged()), this, SLOT(onRecentHistoryChanged()));
    }
    if(m_tree) {
        m_tree->removeEventFilter(this);
        m_tree->setModel(nullptr);
    }
    if(m_proxyModel) {
        m_proxyModel->setSourceModel(nullptr);
    }
}

void QWoSessionManagerTab::buildUi()
{
    QVBoxLayout *rootLayout = new QVBoxLayout(this);
    rootLayout->setContentsMargins(0, 0, 0, 0);
    rootLayout->setSpacing(0);

    m_splitter = new QSplitter(Qt::Horizontal, this);
    m_splitter->setChildrenCollapsible(false);
    m_splitter->setHandleWidth(1);
    rootLayout->addWidget(m_splitter, 1);

    // ================= Left Pane: Session Connection Manager =================
    QWidget *leftPane = new QWidget(m_splitter);
    leftPane->setObjectName("sessionManagerLeftPane");
    leftPane->setMinimumWidth(0);
    QVBoxLayout *leftLayout = new QVBoxLayout(leftPane);
    leftLayout->setContentsMargins(12, 10, 12, 8);
    leftLayout->setSpacing(8);

    // Top Row 1: Mode Tabs (All / Favorites / Recent) + Protocol Filter + Search
    {
        QHBoxLayout *filterRow = new QHBoxLayout();
        filterRow->setSpacing(6);

        m_viewModeGroup = new QButtonGroup(this);
        m_viewModeGroup->setExclusive(true);

        auto makePill = [=](const QString& text, const QString& iconPath, int id) -> QToolButton* {
            QToolButton *btn = new QToolButton(leftPane);
            btn->setObjectName("sessionFilterPill");
            btn->setCheckable(true);
            btn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
            btn->setIcon(QIcon(iconPath));
            btn->setIconSize(QSize(15, 15));
            btn->setText(text);
            btn->setMinimumHeight(28);
            m_viewModeGroup->addButton(btn, id);
            return btn;
        };

        QToolButton *btnAll = makePill(tr("All Sessions"), "../private/skins/black/nodes.png", 0);
        QToolButton *btnFav = makePill(tr("Favorites"), "../private/skins/black/mark.png", 1);
        QToolButton *btnRec = makePill(tr("Recent"), "../private/skins/black/history.png", 2);
        btnAll->setChecked(true);

        filterRow->addWidget(btnAll);
        filterRow->addWidget(btnFav);
        filterRow->addWidget(btnRec);

        m_comboProtocol = new QComboBox(leftPane);
        m_comboProtocol->setMinimumWidth(115);
        m_comboProtocol->addItem(tr("All Protocols"), static_cast<int>(All));
        m_comboProtocol->addItem(QIcon("../private/skins/black/ssh2.png"), "SSH", static_cast<int>(SshWithSftp));
        m_comboProtocol->addItem(QIcon("../private/skins/black/sftp.png"), "SFTP", static_cast<int>(SftpOnly));
        m_comboProtocol->addItem(QIcon("../private/skins/black/telnet.png"), "Telnet", static_cast<int>(Telnet));
        m_comboProtocol->addItem(QIcon("../private/skins/black/rlogin.png"), "RLogin", static_cast<int>(RLogin));
        m_comboProtocol->addItem(QIcon("../private/skins/black/mstsc2.png"), "RDP", static_cast<int>(Mstsc));
        m_comboProtocol->addItem(QIcon("../private/skins/black/vnc2.png"), "VNC", static_cast<int>(Vnc));
        m_comboProtocol->addItem(QIcon("../private/skins/black/link.png"), "Web", static_cast<int>(WebBrowser));
        filterRow->addWidget(m_comboProtocol);

        m_editSearch = new QLineEdit(leftPane);
        m_editSearch->setClearButtonEnabled(true);
        m_editSearch->setPlaceholderText(tr("Search by name, host, user, group or memo..."));
        filterRow->addWidget(m_editSearch, 1);

        leftLayout->addLayout(filterRow);

        QObject::connect(m_viewModeGroup, SIGNAL(buttonClicked(int)), this, SLOT(onViewFilterClicked(int)));
        QObject::connect(m_comboProtocol, SIGNAL(currentIndexChanged(int)), this, SLOT(onProtocolFilterChanged(int)));
        QObject::connect(m_editSearch, SIGNAL(textChanged(QString)), this, SLOT(onSearchTextChanged(QString)));
    }

    // Top Row 2: Action Toolbar (WindTerm style)
    {
        QHBoxLayout *toolRow = new QHBoxLayout();
        toolRow->setSpacing(4);

        auto makeTool = [=](const QString& text, const QString& tip, const QString& iconPath) -> QToolButton* {
            QToolButton *btn = new QToolButton(leftPane);
            btn->setObjectName("sessionToolBtn");
            btn->setIcon(QIcon(iconPath));
            btn->setIconSize(QSize(16, 16));
            if(!text.isEmpty()) {
                btn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
                btn->setText(text);
                btn->setMinimumHeight(28);
            }else{
                btn->setFixedSize(28, 28);
            }
            btn->setToolTip(tip);
            return btn;
        };

        QToolButton *btnConnect = makeTool(tr("Connect"), tr("Connect selected session(s)"), "../private/skins/black/connect.png");
        btnConnect->setObjectName("btnSessionConnectPrimary");
        btnConnect->setMinimumHeight(28);
        QToolButton *btnNew = makeTool(tr("New"), tr("Create new session"), "../private/skins/black/add2.png");
        QToolButton *btnNewGrp = makeTool(tr("Group"), tr("Create new group"), "../private/skins/black/mkdir.png");
        QToolButton *btnEdit = makeTool(tr("Edit"), tr("Edit selected session or group"), "../private/skins/black/edit.png");
        QToolButton *btnDup = makeTool(QString(), tr("Duplicate selected session"), "../private/skins/black/copy.png");
        QToolButton *btnDel = makeTool(QString(), tr("Delete selected item(s)"), "../private/skins/black/delete.png");
        m_btnFavorite = makeTool(QString(), tr("Toggle favorite"), "../private/skins/black/mark.png");

        m_btnMode = makeTool(QString(), tr("Switch Tree / List view"), "../private/skins/black/tree.png");
        m_btnExpand = makeTool(QString(), tr("Expand all groups"), "../private/skins/black/down.png");
        m_btnCollapse = makeTool(QString(), tr("Collapse all groups"), "../private/skins/black/up.png");
        QToolButton *btnRefresh = makeTool(QString(), tr("Refresh session list"), "../private/skins/black/reload.png");
        QToolButton *btnImport = makeTool(tr("Import"), tr("Migrate sessions from WindTerm / XShell / SecureCRT"), "../private/skins/black/import.png");

        m_btnToggleQuick = makeTool(tr("Quick Connect"), tr("Show / Hide Quick Connect panel"), "../private/skins/black/link.png");
        m_btnToggleQuick->setCheckable(true);
        m_btnToggleQuick->setChecked(true);

        toolRow->addWidget(btnConnect);
        toolRow->addWidget(btnNew);
        toolRow->addWidget(btnNewGrp);
        toolRow->addWidget(btnEdit);
        toolRow->addWidget(btnDup);
        toolRow->addWidget(btnDel);
        toolRow->addWidget(m_btnFavorite);

        QFrame *sep1 = new QFrame(leftPane);
        sep1->setFrameShape(QFrame::VLine);
        sep1->setFrameShadow(QFrame::Sunken);
        toolRow->addWidget(sep1);

        toolRow->addWidget(m_btnMode);
        toolRow->addWidget(m_btnExpand);
        toolRow->addWidget(m_btnCollapse);
        toolRow->addWidget(btnRefresh);
        toolRow->addWidget(btnImport);
        toolRow->addStretch(1);
        toolRow->addWidget(m_btnToggleQuick);

        leftLayout->addLayout(toolRow);

        QObject::connect(btnConnect, SIGNAL(clicked()), this, SLOT(onConnectSelected()));
        QObject::connect(btnNew, SIGNAL(clicked()), this, SLOT(onNewSession()));
        QObject::connect(btnNewGrp, SIGNAL(clicked()), this, SLOT(onNewGroup()));
        QObject::connect(btnEdit, SIGNAL(clicked()), this, SLOT(onEditSelected()));
        QObject::connect(btnDup, SIGNAL(clicked()), this, SLOT(onDuplicateSelected()));
        QObject::connect(btnDel, SIGNAL(clicked()), this, SLOT(onDeleteSelected()));
        QObject::connect(m_btnFavorite, SIGNAL(clicked()), this, SLOT(onToggleFavoriteSelected()));
        QObject::connect(m_btnMode, SIGNAL(clicked()), this, SLOT(onSwitchTreeListMode()));
        QObject::connect(m_btnExpand, SIGNAL(clicked()), this, SLOT(onExpandAll()));
        QObject::connect(m_btnCollapse, SIGNAL(clicked()), this, SLOT(onCollapseAll()));
        QObject::connect(btnRefresh, SIGNAL(clicked()), this, SLOT(onRefreshAll()));
        QObject::connect(btnImport, SIGNAL(clicked()), this, SLOT(onMigrateSessions()));
        QObject::connect(m_btnToggleQuick, SIGNAL(toggled(bool)), this, SLOT(onToggleQuickConnectPane(bool)));
    }

    // Main Stacked Content: Page 0 = Sessions Tree/List, Page 1 = Recent Table
    m_contentStack = new QStackedWidget(leftPane);
    leftLayout->addWidget(m_contentStack, 1);

    // Page 0: Sessions TreeView
    {
        m_listModel = QWoHostListModel::instance();
        m_treeModel = QWoHostTreeModel::instance();
        m_proxyModel = new QWoSortFilterProxyModel(4, this);
        m_proxyModel->setRecursiveFilteringEnabled(true);
        syncFavoritesToProxy();

        if(QWoSetting::isListModel("manageTab")) {
            m_btnMode->setIcon(QIcon("../private/skins/black/list.png"));
            m_proxyModel->setSourceModel(m_listModel);
            m_model = m_listModel;
        }else{
            m_btnMode->setIcon(QIcon("../private/skins/black/tree.png"));
            m_proxyModel->setSourceModel(m_treeModel);
            m_model = m_treeModel;
        }

        m_tree = new QWoTreeView(m_contentStack);
        m_tree->setModel(m_proxyModel);
        m_tree->setSelectionBehavior(QAbstractItemView::SelectRows);
        m_tree->setEditTriggers(QAbstractItemView::NoEditTriggers);
        m_tree->setSelectionMode(QAbstractItemView::MultiSelection);
        m_tree->setIndentation(16);
        m_tree->setIconSize(QSize(16, 16));
        m_tree->setUniformRowHeights(true);
        m_tree->header()->setStretchLastSection(true);
        m_tree->header()->setSectionResizeMode(QHeaderView::Interactive);
        m_tree->setAlternatingRowColors(false);
        m_tree->setGroupDragReorderEnabled(true);
        m_tree->installEventFilter(this);
        resizeTreeColumns(true);

        QObject::connect(m_tree->header(), &QHeaderView::sectionResized, this,
                         [this](int logicalIndex, int, int newSize) {
            if(m_resizingTreeColumns || logicalIndex < 0 || logicalIndex >= 3) {
                return;
            }
            if(m_tree && m_tree->header() && m_tree->header()->isVisible()
               && (QApplication::mouseButtons() & Qt::LeftButton)
               && m_tree->header()->underMouse()) {
                m_userResizedTreeColumns = true;
                m_savedColWidths[logicalIndex] = newSize;
            }
        });
        QObject::connect(m_tree, &QWoTreeView::groupOrderChangeRequested, this,
                         [this](const QString &src, const QString &dst, bool after) {
            if(m_model != m_treeModel || (m_editSearch && !m_editSearch->text().trimmed().isEmpty())) {
                return;
            }
            if(QWoSshConf::instance()->moveGroupRelative(src, dst, after)) {
                onRefreshAll();
            }
        });
        QObject::connect(m_tree, SIGNAL(doubleClicked(QModelIndex)), this, SLOT(onTreeDoubleClicked(QModelIndex)));
        QObject::connect(m_tree, SIGNAL(returnKeyPressed()), this, SLOT(onConnectSelected()));
        QObject::connect(m_tree, SIGNAL(itemChanged(QModelIndex)), this, SLOT(onTreeSelectionChanged()));
        QObject::connect(m_treeModel.data(), &QAbstractItemModel::modelReset, this, [=]() {
            restoreSessionsExpandState();
            updateStatusLabel();
        });
        QObject::connect((QWoTreeView*)m_tree, &QTreeView::expanded, this, [=](const QModelIndex& idx) {
            if(idx.data(ROLE_GROUP).isValid() && m_editSearch->text().isEmpty()) {
                saveSessionsExpandState();
            }
            resizeTreeColumns(false);
        });
        QObject::connect((QWoTreeView*)m_tree, &QTreeView::collapsed, this, [=](const QModelIndex& idx) {
            if(idx.data(ROLE_GROUP).isValid() && m_editSearch->text().isEmpty()) {
                saveSessionsExpandState();
            }
        });

        m_contentStack->addWidget(m_tree);
    }

    // Page 1: Recent Sessions + Quick Connect History
    {
        QWidget *recentPage = new QWidget(m_contentStack);
        QVBoxLayout *recLayout = new QVBoxLayout(recentPage);
        recLayout->setContentsMargins(0, 0, 0, 0);
        recLayout->setSpacing(6);

        m_recentTree = new QTreeWidget(recentPage);
        m_recentTree->setColumnCount(4);
        m_recentTree->setHeaderLabels(QStringList() << tr("Session / Target") << tr("Protocol") << tr("Address / Detail") << tr("Source"));
        m_recentTree->setRootIsDecorated(false);
        m_recentTree->setUniformRowHeights(true);
        m_recentTree->header()->setStretchLastSection(true);
        m_recentTree->setSelectionBehavior(QAbstractItemView::SelectRows);
        m_recentTree->setEditTriggers(QAbstractItemView::NoEditTriggers);
        m_recentTree->setContextMenuPolicy(Qt::CustomContextMenu);
        m_recentTree->setColumnWidth(0, 220);
        m_recentTree->setColumnWidth(1, 90);
        m_recentTree->setColumnWidth(2, 200);
        recLayout->addWidget(m_recentTree, 1);

        QHBoxLayout *recFoot = new QHBoxLayout();
        recFoot->addStretch(1);
        QPushButton *btnClearRec = new QPushButton(QIcon("../private/skins/black/removeall.png"), tr("Clear History"), recentPage);
        recFoot->addWidget(btnClearRec);
        recLayout->addLayout(recFoot);

        QObject::connect(m_recentTree, SIGNAL(itemDoubleClicked(QTreeWidgetItem*,int)),
                         this, SLOT(onRecentItemDoubleClicked(QTreeWidgetItem*,int)));
        QObject::connect(m_recentTree, SIGNAL(customContextMenuRequested(QPoint)),
                         this, SLOT(onRecentContextMenu(QPoint)));
        QObject::connect(btnClearRec, SIGNAL(clicked()), this, SLOT(onClearRecentClicked()));

        m_contentStack->addWidget(recentPage);
    }

    // Bottom Quick Launch & Status Strip
    {
        QHBoxLayout *footRow = new QHBoxLayout();
        footRow->setSpacing(8);

        QPushButton *btnLocal = new QPushButton(QIcon("../private/skins/black/console.png"), tr("Local Shell / WSL"), leftPane);
        QMenu *localMenu = new QMenu(btnLocal);
        QObject::connect(localMenu, &QMenu::aboutToShow, this, [=]() {
            localMenu->clear();
            localMenu->addAction(QIcon("../private/skins/black/console.png"), tr("Default Local Shell (Alt+L)"), this, [=]() {
                emit openLocalShellRequested();
            });
            QList<QWoUtils::LocalShellProfile> shells = QWoUtils::availableLocalShells(false);
            bool addedShellSep = false;
            bool addedWslSep = false;
            for(const QWoUtils::LocalShellProfile &p : shells) {
                if(p.category == "shell") {
                    if(!addedShellSep) {
                        localMenu->addSeparator();
                        addedShellSep = true;
                    }
                    localMenu->addAction(QIcon("../private/skins/black/console.png"), p.name, this, [=]() {
                        emit openLocalShellWithCommandRequested(p.command, p.name);
                    });
                }
            }
            for(const QWoUtils::LocalShellProfile &p : shells) {
                if(p.category == "wsl") {
                    if(!addedWslSep) {
                        localMenu->addSeparator();
                        addedWslSep = true;
                    }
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

        QPushButton *btnSerial = new QPushButton(QIcon("../private/skins/black/serialport.png"), tr("SerialPort"), leftPane);
        QPushButton *btnKeys = new QPushButton(QIcon("../private/skins/black/keyset.png"), tr("SSH Keys"), leftPane);
        m_lblStatus = new QLabel(leftPane);

        footRow->addWidget(btnLocal);
        footRow->addWidget(btnSerial);
        footRow->addWidget(btnKeys);
        footRow->addStretch(1);
        footRow->addWidget(m_lblStatus);
        leftLayout->addLayout(footRow);

        QObject::connect(btnSerial, SIGNAL(clicked()), this, SIGNAL(openSerialPortRequested()));
        QObject::connect(btnKeys, &QPushButton::clicked, this, [=]() {
            QWoIdentifyDialog::open(true, this);
        });
    }

    // ================= Right Pane: Embedded Quick Connect =================
    m_quickPane = new QWidget(m_splitter);
    m_quickPane->setObjectName("sessionManagerQuickPane");
    m_quickPane->setMinimumWidth(240);
    m_quickPane->setMaximumWidth(460);
    QVBoxLayout *quickPaneLayout = new QVBoxLayout(m_quickPane);
    quickPaneLayout->setContentsMargins(0, 0, 0, 0);
    quickPaneLayout->setSpacing(0);

    // Quick Connect title header
    {
        QWidget *hdr = new QWidget(m_quickPane);
        hdr->setObjectName("quickConnectHeader");
        QHBoxLayout *hdrLayout = new QHBoxLayout(hdr);
        hdrLayout->setContentsMargins(10, 5, 6, 5);
        hdrLayout->setSpacing(6);
        QLabel *ico = new QLabel(hdr);
        ico->setPixmap(QPixmap("../private/skins/black/connect.png").scaled(16, 16, Qt::KeepAspectRatio, Qt::SmoothTransformation));
        QLabel *title = new QLabel(tr("Quick Connect"), hdr);
        title->setObjectName("quickSectionTitle");

        QToolButton *btnCloseQuick = new QToolButton(hdr);
        btnCloseQuick->setObjectName("btnCloseQuickPane");
        btnCloseQuick->setIcon(QIcon("../private/skins/black/tabclose.png"));
        btnCloseQuick->setIconSize(QSize(13, 13));
        btnCloseQuick->setFixedSize(26, 26);
        btnCloseQuick->setToolTip(tr("Close Quick Connect"));
        QObject::connect(btnCloseQuick, &QToolButton::clicked, this, [=]() {
            if(m_btnToggleQuick) {
                m_btnToggleQuick->setChecked(false);
            }else{
                onToggleQuickConnectPane(false);
            }
        });

        hdrLayout->addWidget(ico);
        hdrLayout->addWidget(title);
        hdrLayout->addStretch(1);
        hdrLayout->addWidget(btnCloseQuick);
        quickPaneLayout->addWidget(hdr);
    }

    QScrollArea *scroll = new QScrollArea(m_quickPane);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    m_quickConnect = new QWoQuickConnectWidget(true, scroll);
    scroll->setWidget(m_quickConnect);
    quickPaneLayout->addWidget(scroll, 1);

    QObject::connect(m_quickConnect, SIGNAL(readyToConnect(QString,int)), this, SIGNAL(readyToConnect(QString,int)));
    QObject::connect(m_quickConnect, SIGNAL(openLocalShellRequested()), this, SIGNAL(openLocalShellRequested()));
    QObject::connect(m_quickConnect, SIGNAL(openLocalShellWithCommandRequested(QString,QString)), this, SIGNAL(openLocalShellWithCommandRequested(QString,QString)));
    QObject::connect(m_quickConnect, SIGNAL(openSerialPortRequested(QString)), this, SIGNAL(openSerialPortRequested(QString)));
    QObject::connect(m_quickConnect, &QWoQuickConnectWidget::sessionSaved, this, [=](const QString& name) {
        onRefreshAll();
        scrollToSession(name);
    });
    QObject::connect(m_quickConnect, &QWoQuickConnectWidget::connectTriggered, this, [=]() {
        rebuildRecentList();
    });

    m_splitter->addWidget(leftPane);
    m_splitter->addWidget(m_quickPane);
    m_splitter->setStretchFactor(0, 3);
    m_splitter->setStretchFactor(1, 1);

    bool showQuick = QWoSetting::value("sessionManager/showQuickConnect", true).toBool();
    if(m_btnToggleQuick) {
        m_btnToggleQuick->setChecked(showQuick);
    }
    m_quickPane->setVisible(showQuick);

    updateStatusLabel();
}

void QWoSessionManagerTab::focusQuickConnect()
{
    if(m_btnToggleQuick && !m_btnToggleQuick->isChecked()) {
        m_btnToggleQuick->setChecked(true);
    }
    if(m_quickPane) {
        m_quickPane->setVisible(true);
    }
    if(m_quickConnect) {
        m_quickConnect->refreshGroups();
        m_quickConnect->refreshHistory();
        m_quickConnect->focusPrimaryInput();
    }
}

void QWoSessionManagerTab::setActiveTargets(const QStringList &targets)
{
    m_activeTargets.clear();
    for(int i = 0; i < targets.size(); ++i) {
        m_activeTargets.insert(targets.at(i));
    }
    updateStatusLabel();
}

void QWoSessionManagerTab::bindRecentHistory(QWoRecentHistory *recent)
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

void QWoSessionManagerTab::refreshAll()
{
    onRefreshAll();
}

bool QWoSessionManagerTab::handleTabMouseEvent(QMouseEvent *ev)
{
    Q_UNUSED(ev);
    return false;
}

void QWoSessionManagerTab::handleTabContextMenu(QMenu *menu)
{
    Q_UNUSED(menu);
}

QMap<QString, QString> QWoSessionManagerTab::collectUnsafeCloseMessage()
{
    return QMap<QString, QString>();
}

bool QWoSessionManagerTab::handleCustomProperties()
{
    return false;
}

bool QWoSessionManagerTab::isRemoteSession()
{
    return false;
}

bool QWoSessionManagerTab::eventFilter(QObject *obj, QEvent *ev)
{
    if(obj == m_tree) {
        if(ev->type() == QEvent::ContextMenu) {
            return handleTreeContextMenu(static_cast<QContextMenuEvent*>(ev));
        }else if(ev->type() == QEvent::KeyPress) {
            QKeyEvent *ke = static_cast<QKeyEvent*>(ev);
            const Qt::KeyboardModifiers mods = ke->modifiers()
                & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier);
            if(ke->key() == Qt::Key_Delete && mods == Qt::NoModifier) {
                onDeleteSelected();
                return true;
            }
        }else if(ev->type() == QEvent::Show) {
            restoreSessionsExpandState();
        }
    }
    return QWoShowerWidget::eventFilter(obj, ev);
}

void QWoSessionManagerTab::onViewFilterClicked(int mode)
{
    m_viewMode = mode;
    if(mode == 2) {
        m_contentStack->setCurrentIndex(1);
        rebuildRecentList();
    }else{
        m_contentStack->setCurrentIndex(0);
        syncFavoritesToProxy();
        m_proxyModel->setFavoriteOnly(mode == 1);
        if(mode == 1) {
            QMetaObject::invokeMethod(m_tree, "expandAll", Qt::QueuedConnection);
        }else if(m_editSearch->text().isEmpty()) {
            restoreSessionsExpandState();
        }
    }
    updateStatusLabel();
}

void QWoSessionManagerTab::onProtocolFilterChanged(int idx)
{
    int hostType = m_comboProtocol->itemData(idx).toInt();
    m_proxyModel->setProtocolFilter(hostType);
    if(hostType != All || !m_editSearch->text().isEmpty() || m_viewMode == 1) {
        QMetaObject::invokeMethod(m_tree, "expandAll", Qt::QueuedConnection);
    }else{
        restoreSessionsExpandState();
    }
    if(m_viewMode == 2) {
        rebuildRecentList();
    }
}

void QWoSessionManagerTab::onSearchTextChanged(const QString &txt)
{
    if(m_viewMode == 2) {
        rebuildRecentList();
        return;
    }
    QStringList sets = txt.split(' ');
    for(QStringList::iterator iter = sets.begin(); iter != sets.end(); ) {
        if(*iter == "") {
            iter = sets.erase(iter);
        }else{
            ++iter;
        }
    }
    QRegExp regex(sets.join(".*"), Qt::CaseInsensitive);
    regex.setPatternSyntax(QRegExp::RegExp2);
    m_proxyModel->setFilterRegExp(regex);
    m_proxyModel->setFilterRole(ROLE_REFILTER);
    if(txt.isEmpty() && m_proxyModel->protocolFilter() == All && !m_proxyModel->favoriteOnly()) {
        restoreSessionsExpandState();
    }else{
        QMetaObject::invokeMethod(m_tree, "expandAll", Qt::QueuedConnection);
    }
}

void QWoSessionManagerTab::onConnectSelected()
{
    if(m_viewMode == 2) {
        QTreeWidgetItem *it = m_recentTree->currentItem();
        if(it) {
            onRecentItemDoubleClicked(it, 0);
        }
        return;
    }
    QList<HostInfo> hosts = selectedHosts();
    if(hosts.isEmpty()) {
        QModelIndex idx = m_tree->currentIndex();
        if(idx.isValid() && idx.data(ROLE_GROUP).isValid()) {
            if(m_tree->isExpanded(idx)) {
                m_tree->collapse(idx);
            }else{
                m_tree->expand(idx);
            }
        }
        return;
    }
    if(hosts.size() == 1) {
        connectHost(hosts.first());
    }else{
        QStringList targets;
        for(int i = 0; i < hosts.size(); ++i) {
            targets.append(hosts.at(i).name);
        }
        emit readyToConnectBatch(targets, false);
    }
}

void QWoSessionManagerTab::onNewSession()
{
    QWoSessionProperty dlg(this);
    QString grp = currentSelectedGroup();
    if(!grp.isEmpty()) {
        dlg.setGroup(grp);
    }
    QObject::connect(&dlg, SIGNAL(readyToConnect(QString,int)), this, SIGNAL(readyToConnect(QString,int)));
    int ret = dlg.exec();
    if(ret == QWoSessionProperty::Save || ret == QWoSessionProperty::Connect) {
        onRefreshAll();
        scrollToSession(dlg.lastSaveName());
    }
}

void QWoSessionManagerTab::onNewGroup()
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
        onRefreshAll();
    }
}

void QWoSessionManagerTab::onEditSelected()
{
    if(m_viewMode == 2) {
        return;
    }
    QModelIndex idx = m_tree->currentIndex();
    if(!idx.isValid()) {
        return;
    }
    QVariant groupVar = idx.data(ROLE_GROUP);
    if(groupVar.isValid()) {
        const GroupInfo &gi = groupVar.value<GroupInfo>();
        QWoGroupInputDialog dlg(gi.name, gi.order, this);
        QPointer<QWoGroupInputDialog> dlgPtr(&dlg);
        QObject::connect(&dlg, &QWoGroupInputDialog::apply, this, [&](const QString& name, int order) {
            if(gi.name != name) {
                if(QWoSshConf::instance()->groupNameList().contains(name)) {
                    QKxMessageBox::warning(dlgPtr ? static_cast<QWidget*>(dlgPtr.data()) : static_cast<QWidget*>(this),
                                           tr("Group"),
                                           tr("A group named \"%1\" already exists.").arg(name));
                    return;
                }
                QWoSshConf::instance()->updateGroup(gi.name, order);
                QWoSshConf::instance()->renameGroup(name, gi.name);
                QWoSshConf::instance()->renameServerGroup(name, gi.name);
            }else{
                QWoSshConf::instance()->updateGroup(name, order);
            }
            if(dlgPtr) {
                dlgPtr->accept();
            }
        });
        if(dlg.exec() == QDialog::Accepted) {
            onRefreshAll();
        }
        return;
    }
    QVariant hostVar = idx.data(ROLE_HOSTINFO);
    if(!hostVar.isValid()) {
        return;
    }
    HostInfo hi = hostVar.value<HostInfo>();
    QWoSessionProperty dlg(this);
    if(!dlg.setSession(hi.name)) {
        return;
    }
    QObject::connect(&dlg, SIGNAL(readyToConnect(QString,int)), this, SIGNAL(readyToConnect(QString,int)));
    int ret = dlg.exec();
    if(ret == QWoSessionProperty::Save || ret == QWoSessionProperty::Connect) {
        onRefreshAll();
        scrollToSession(dlg.lastSaveName());
    }
}

void QWoSessionManagerTab::onDuplicateSelected()
{
    if(m_viewMode == 2) {
        return;
    }
    QModelIndex idx = m_tree->currentIndex();
    if(!idx.isValid()) {
        return;
    }
    QVariant hostVar = idx.data(ROLE_HOSTINFO);
    if(!hostVar.isValid()) {
        return;
    }
    HostInfo hi = hostVar.value<HostInfo>();
    QString baseName = hi.name + ".Copy";
    QString finalName = baseName;
    if(QWoSshConf::instance()->exists(finalName)) {
        for(int i = 2; i < 100; ++i) {
            QString candidate = QString("%1%2").arg(baseName).arg(i);
            if(!QWoSshConf::instance()->exists(candidate)) {
                finalName = candidate;
                break;
            }
        }
    }
    hi.name = finalName;
    if(QWoSshConf::instance()->append(hi)) {
        onRefreshAll();
        QMetaObject::invokeMethod(this, "editSessionLater", Qt::QueuedConnection, Q_ARG(QString, hi.name));
    }
}

void QWoSessionManagerTab::onDeleteSelected()
{
    if(m_viewMode == 2) {
        return;
    }
    QItemSelectionModel *sel = m_tree->selectionModel();
    QModelIndexList rows = sel->selectedRows();
    if(rows.isEmpty()) {
        return;
    }
    QMessageBox::StandardButton btn = QKxMessageBox::warning(
        this, tr("Delete"), tr("Delete all selected item(s)?"), QMessageBox::Ok | QMessageBox::No);
    if(btn == QMessageBox::No) {
        return;
    }
    QStringList favs = QWoSetting::favoriteSessions();
    bool favChanged = false;
    for(int i = 0; i < rows.size(); ++i) {
        QModelIndex idx = rows.at(i);
        QVariant groupVar = idx.data(ROLE_GROUP);
        if(groupVar.isValid()) {
            const GroupInfo &gi = groupVar.value<GroupInfo>();
            const QList<HostInfo> allHosts = QWoSshConf::instance()->hostList();
            for(int h = 0; h < allHosts.size(); ++h) {
                if(allHosts.at(h).group == gi.name && favs.removeAll(allHosts.at(h).name) > 0) {
                    favChanged = true;
                }
            }
            QWoSshConf::instance()->removeServerByGroup(gi.name);
            QWoSshConf::instance()->removeGroup(gi.name);
        }else{
            QVariant hostVar = idx.data(ROLE_HOSTINFO);
            if(hostVar.isValid()) {
                QString name = hostVar.value<HostInfo>().name;
                QWoSshConf::instance()->removeServer(name);
                if(favs.removeAll(name) > 0) {
                    favChanged = true;
                }
            }
        }
    }
    if(favChanged) {
        QWoSetting::setFavoriteSessions(favs);
    }
    onRefreshAll();
}

void QWoSessionManagerTab::onToggleFavoriteSelected()
{
    if(m_viewMode == 2) {
        return;
    }
    QList<HostInfo> hosts = selectedHosts();
    if(hosts.isEmpty()) {
        return;
    }
    for(int i = 0; i < hosts.size(); ++i) {
        QWoSetting::toggleFavoriteSession(hosts.at(i).name);
    }
    syncFavoritesToProxy();
    updateStatusLabel();
}

void QWoSessionManagerTab::onSwitchTreeListMode()
{
    if(m_model == m_listModel) {
        m_btnMode->setIcon(QIcon("../private/skins/black/tree.png"));
        m_proxyModel->setSourceModel(m_treeModel);
        m_model = m_treeModel;
        QWoSetting::setListModel("manageTab", false);
        restoreSessionsExpandState();
    }else{
        m_btnMode->setIcon(QIcon("../private/skins/black/list.png"));
        m_proxyModel->setSourceModel(m_listModel);
        m_model = m_listModel;
        QWoSetting::setListModel("manageTab", true);
    }
    resizeTreeColumns(false);
}

void QWoSessionManagerTab::onExpandAll()
{
    if(m_model == m_treeModel) {
        m_tree->expandAll();
        saveSessionsExpandState();
    }
}

void QWoSessionManagerTab::onCollapseAll()
{
    if(m_model == m_treeModel) {
        m_tree->collapseAll();
        saveSessionsExpandState();
    }
}

void QWoSessionManagerTab::onRefreshAll()
{
    QWoSshConf::instance()->refresh();
    m_listModel->refreshList();
    m_treeModel->refreshList();
    syncFavoritesToProxy();
    resizeTreeColumns();
    if(m_quickConnect) {
        m_quickConnect->refreshGroups();
        m_quickConnect->refreshHistory();
    }
    if(m_viewMode == 2) {
        rebuildRecentList();
    }
    updateStatusLabel();
}

void QWoSessionManagerTab::onMigrateSessions()
{
    QWoDBMigrateDialog dlg(this, QWoDBMigrateDialog::SourceWindTermFile);
    dlg.exec();
    onRefreshAll();
}

void QWoSessionManagerTab::onToggleQuickConnectPane(bool checked)
{
    if(m_quickPane) {
        m_quickPane->setVisible(checked);
        if(checked && m_splitter) {
            QList<int> sizes = m_splitter->sizes();
            if(sizes.size() >= 2 && sizes.at(1) < 340) {
                int total = sizes.at(0) + sizes.at(1);
                int qW = qMin(360, qMax(340, total / 3));
                m_splitter->setSizes(QList<int>() << qMax(200, total - qW) << qW);
            }
        }
    }
    QWoSetting::setValue("sessionManager/showQuickConnect", checked);
}

void QWoSessionManagerTab::onTreeDoubleClicked(const QModelIndex &idx)
{
    if(!idx.isValid()) {
        return;
    }
    QModelIndex col0 = (idx.column() == 0) ? idx : idx.sibling(idx.row(), 0);
    QVariant hostVar = col0.data(ROLE_HOSTINFO);
    if(!hostVar.isValid()) {
        if(col0.data(ROLE_GROUP).isValid()) {
            if(idx.column() != 0 && m_tree) {
                m_tree->setExpanded(col0, !m_tree->isExpanded(col0));
            }
            saveSessionsExpandState();
        }
        return;
    }
    connectHost(hostVar.value<HostInfo>());
}

void QWoSessionManagerTab::onTreeSelectionChanged()
{
    updateStatusLabel();
}

void QWoSessionManagerTab::onRecentItemDoubleClicked(QTreeWidgetItem *item, int col)
{
    Q_UNUSED(col);
    if(item == nullptr) {
        return;
    }
    QString kind = item->data(0, Qt::UserRole + 1).toString();
    if(kind == "saved") {
        QString name = item->data(0, Qt::UserRole + 2).toString();
        int openType = item->data(0, Qt::UserRole + 3).toInt();
        emit readyToConnect(name, openType);
    }else if(kind == "quick") {
        QVariantMap entry = item->data(0, Qt::UserRole + 2).toMap();
        if(m_quickConnect) {
            focusQuickConnect();
            m_quickConnect->populateFromHistoryEntry(entry);
            m_quickConnect->onConnectClicked();
        }
    }
}

void QWoSessionManagerTab::onRecentContextMenu(const QPoint &pos)
{
    QTreeWidgetItem *item = m_recentTree->itemAt(pos);
    if(item == nullptr) {
        return;
    }
    QMenu menu(this);
    QString kind = item->data(0, Qt::UserRole + 1).toString();
    menu.addAction(QIcon("../private/skins/black/connect.png"), tr("Connect"), this, [=]() {
        onRecentItemDoubleClicked(item, 0);
    });
    if(kind == "quick") {
        QVariantMap entry = item->data(0, Qt::UserRole + 2).toMap();
        menu.addAction(QIcon("../private/skins/black/edit.png"), tr("Fill in Quick Connect"), this, [=]() {
            focusQuickConnect();
            if(m_quickConnect) {
                m_quickConnect->populateFromHistoryEntry(entry);
            }
        });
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
                    onRefreshAll();
                }
            });
        }
    }else if(kind == "saved") {
        QString name = item->data(0, Qt::UserRole + 2).toString();
        menu.addAction(QIcon("../private/skins/black/edit.png"), tr("Edit Session"), this, [=]() {
            QWoSessionProperty dlg(this);
            if(dlg.setSession(name)) {
                QObject::connect(&dlg, SIGNAL(readyToConnect(QString,int)), this, SIGNAL(readyToConnect(QString,int)));
                if(dlg.exec() >= QWoSessionProperty::Save) {
                    onRefreshAll();
                }
            }
        });
    }
    menu.exec(m_recentTree->viewport()->mapToGlobal(pos));
}

void QWoSessionManagerTab::onClearRecentClicked()
{
    if(m_recentHistory) {
        m_recentHistory->clearAll();
    }
    QWoSetting::clearQuickConnectHistory();
    if(m_quickConnect) {
        m_quickConnect->refreshHistory();
    }
    rebuildRecentList();
}

void QWoSessionManagerTab::onDataReset()
{
    syncFavoritesToProxy();
    updateStatusLabel();
    if(m_viewMode == 2) {
        rebuildRecentList();
    }
}

void QWoSessionManagerTab::onRecentHistoryChanged()
{
    if(m_viewMode == 2) {
        rebuildRecentList();
    }
}

void QWoSessionManagerTab::onOpenSsh()
{
    QList<HostInfo> hosts = selectedHosts();
    if(!hosts.isEmpty()) {
        emit readyToConnect(hosts.first().name, EOT_SSH);
    }
}

void QWoSessionManagerTab::onOpenSftp()
{
    QList<HostInfo> hosts = selectedHosts();
    if(!hosts.isEmpty()) {
        emit readyToConnect(hosts.first().name, EOT_SFTP);
    }
}

void QWoSessionManagerTab::onOpenTelnet()
{
    QList<HostInfo> hosts = selectedHosts();
    if(!hosts.isEmpty()) {
        emit readyToConnect(hosts.first().name, EOT_TELNET);
    }
}

void QWoSessionManagerTab::onOpenRLogin()
{
    QList<HostInfo> hosts = selectedHosts();
    if(!hosts.isEmpty()) {
        emit readyToConnect(hosts.first().name, EOT_RLOGIN);
    }
}

void QWoSessionManagerTab::onOpenMstsc()
{
    QList<HostInfo> hosts = selectedHosts();
    if(!hosts.isEmpty()) {
        emit readyToConnect(hosts.first().name, EOT_MSTSC);
    }
}

void QWoSessionManagerTab::onOpenVnc()
{
    QList<HostInfo> hosts = selectedHosts();
    if(!hosts.isEmpty()) {
        emit readyToConnect(hosts.first().name, EOT_VNC);
    }
}

void QWoSessionManagerTab::onOpenInDifferentTabs()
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

void QWoSessionManagerTab::onOpenInSameTabSplit()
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

void QWoSessionManagerTab::onCopyHostAddress()
{
    QList<HostInfo> hosts = selectedHosts();
    if(hosts.isEmpty()) {
        return;
    }
    QClipboard *clip = QGuiApplication::clipboard();
    clip->setText(hosts.first().host);
}

void QWoSessionManagerTab::onActivateExistingTab()
{
    QList<HostInfo> hosts = selectedHosts();
    if(!hosts.isEmpty()) {
        emit activateSessionTabRequested(hosts.first().name);
    }
}

void QWoSessionManagerTab::rebuildRecentList()
{
    if(m_recentTree == nullptr) {
        return;
    }
    m_recentTree->clear();
    QString filter = m_editSearch ? m_editSearch->text().trimmed() : QString();
    int protoFilter = m_comboProtocol ? m_comboProtocol->currentData().toInt() : static_cast<int>(All);

    // 1. Saved recent sessions
    if(m_recentHistory) {
        QList<QWoRecentHistory::RecentHistoryData> list = m_recentHistory->recentList();
        for(int i = 0; i < list.size(); ++i) {
            const QWoRecentHistory::RecentHistoryData &rhd = list.at(i);
            HostInfo hi = QWoSshConf::instance()->find(rhd.name);
            if(!hi.isValid()) {
                continue;
            }
            if(protoFilter != All && static_cast<int>(hi.type) != protoFilter) {
                continue;
            }
            QString detail = QString("%1@%2:%3").arg(hi.user, hi.host).arg(hi.port);
            if(!filter.isEmpty()
                    && !hi.name.contains(filter, Qt::CaseInsensitive)
                    && !detail.contains(filter, Qt::CaseInsensitive)) {
                continue;
            }
            QTreeWidgetItem *item = new QTreeWidgetItem(m_recentTree);
            item->setIcon(0, QIcon(QWoQuickConnectWidget::protocolIconPath(rhd.type)));
            item->setText(0, rhd.name);
            item->setText(1, QWoQuickConnectWidget::protocolLabel(rhd.type));
            item->setText(2, detail);
            item->setText(3, tr("Saved"));
            item->setData(0, Qt::UserRole + 1, QStringLiteral("saved"));
            item->setData(0, Qt::UserRole + 2, rhd.name);
            item->setData(0, Qt::UserRole + 3, rhd.type);
        }
    }

    // 2. Quick Connect history
    QVariantList quickList = QWoSetting::quickConnectHistory();
    for(int i = 0; i < quickList.size(); ++i) {
        QVariantMap entry = quickList.at(i).toMap();
        int openType = entry.value("openType", EOT_SSH).toInt();
        EHostType ht = QWoQuickConnectWidget::openTypeToHostType(openType);
        if(protoFilter != All && static_cast<int>(ht) != protoFilter) {
            continue;
        }
        QString display = entry.value("display").toString();
        QString host = entry.value("host").toString();
        int port = entry.value("port", 0).toInt();
        QString user = entry.value("user").toString();
        QString detail = (openType == EOT_SERIALPORT)
            ? QString("%1 (%2)").arg(entry.value("serialPort").toString(), entry.value("baudRate").toString())
            : (openType == EOT_PTY ? tr("Local Shell") : QString("%1:%2").arg(host).arg(port));
        if(!filter.isEmpty()
                && !display.contains(filter, Qt::CaseInsensitive)
                && !detail.contains(filter, Qt::CaseInsensitive)
                && !user.contains(filter, Qt::CaseInsensitive)) {
            continue;
        }
        QTreeWidgetItem *item = new QTreeWidgetItem(m_recentTree);
        item->setIcon(0, QIcon(QWoQuickConnectWidget::protocolIconPath(openType)));
        item->setText(0, display.isEmpty() ? detail : display);
        item->setText(1, QWoQuickConnectWidget::protocolLabel(openType));
        item->setText(2, detail);
        item->setText(3, tr("Quick Connect"));
        item->setData(0, Qt::UserRole + 1, QStringLiteral("quick"));
        item->setData(0, Qt::UserRole + 2, entry);
    }
    resizeRecentColumns();
}

void QWoSessionManagerTab::updateStatusLabel()
{
    if(m_lblStatus == nullptr) {
        return;
    }
    int total = QWoSshConf::instance()->hostCount();
    int favs = QWoSetting::favoriteSessions().size();
    int active = m_activeTargets.size();
    m_lblStatus->setText(tr("Total: %1 | Favorites: %2 | Active: %3").arg(total).arg(favs).arg(active));
}

void QWoSessionManagerTab::syncFavoritesToProxy()
{
    if(m_proxyModel == nullptr) {
        return;
    }
    QStringList favList = QWoSetting::favoriteSessions();
    QSet<QString> favSet;
    for(int i = 0; i < favList.size(); ++i) {
        favSet.insert(favList.at(i));
    }
    m_proxyModel->setFavoriteSet(favSet);
}

void QWoSessionManagerTab::resizeTreeColumns(bool force)
{
    if(m_tree == nullptr || m_tree->model() == nullptr) {
        return;
    }
    const int colCount = m_tree->model()->columnCount();
    m_resizingTreeColumns = true;
    if(!force && m_userResizedTreeColumns) {
        for(int c = 0; c < 3 && c < colCount; ++c) {
            if(m_savedColWidths[c] > 0) {
                m_tree->setColumnWidth(c, m_savedColWidths[c]);
            }
        }
        m_resizingTreeColumns = false;
        return;
    }
    const int vpW = (m_tree->viewport() && m_tree->viewport()->width() > 200)
        ? m_tree->viewport()->width()
        : qMax(640, m_tree->width());
    if(colCount > 0) {
        m_tree->resizeColumnToContents(0);
        const int maxCol0 = qMax(300, int(vpW * 0.44));
        m_tree->setColumnWidth(0, qBound(160, m_tree->columnWidth(0) + 24, maxCol0));
    }
    if(colCount > 1) {
        m_tree->resizeColumnToContents(1);
        const int maxCol1 = qMax(260, int(vpW * 0.36));
        m_tree->setColumnWidth(1, qBound(140, m_tree->columnWidth(1) + 20, maxCol1));
    }
    if(colCount > 2) {
        m_tree->resizeColumnToContents(2);
        m_tree->setColumnWidth(2, qBound(72, m_tree->columnWidth(2) + 18, 130));
    }
    m_resizingTreeColumns = false;
}

void QWoSessionManagerTab::resizeRecentColumns()
{
    if(m_recentTree == nullptr) {
        return;
    }
    const int vpW = (m_recentTree->viewport() && m_recentTree->viewport()->width() > 200)
        ? m_recentTree->viewport()->width()
        : qMax(640, m_recentTree->width());
    m_recentTree->resizeColumnToContents(0);
    m_recentTree->setColumnWidth(0, qBound(160, m_recentTree->columnWidth(0) + 24, qMax(280, int(vpW * 0.40))));
    m_recentTree->resizeColumnToContents(1);
    m_recentTree->setColumnWidth(1, qBound(72, m_recentTree->columnWidth(1) + 18, 130));
    m_recentTree->resizeColumnToContents(2);
    m_recentTree->setColumnWidth(2, qBound(160, m_recentTree->columnWidth(2) + 20, qMax(260, int(vpW * 0.36))));
}

void QWoSessionManagerTab::restoreSessionsExpandState()
{
    QPointer<QWoSessionManagerTab> that = this;
    QTimer::singleShot(80, this, [=]() {
        if(that == nullptr || m_tree == nullptr) {
            return;
        }
        QAbstractItemModel *model = m_tree->model();
        if(model == nullptr) {
            return;
        }
        QStringList expands = QWoSetting::sessionsGroupExpand("manageTab");
        bool firstTime = expands.isEmpty();
        for(int i = 0; i < model->rowCount(); ++i) {
            QModelIndex idx = model->index(i, 0);
            QVariant v = idx.data(ROLE_GROUP);
            if(!v.isValid()) {
                continue;
            }
            const GroupInfo &gi = v.value<GroupInfo>();
            if(firstTime || expands.contains(gi.name)) {
                m_tree->expand(idx);
            }else{
                m_tree->collapse(idx);
            }
        }
        resizeTreeColumns(false);
    });
}

void QWoSessionManagerTab::saveSessionsExpandState()
{
    QPointer<QWoSessionManagerTab> that = this;
    QTimer::singleShot(80, this, [=]() {
        if(that == nullptr || m_tree == nullptr) {
            return;
        }
        QAbstractItemModel *model = m_tree->model();
        if(model == nullptr) {
            return;
        }
        QStringList expands;
        for(int i = 0; i < model->rowCount(); ++i) {
            QModelIndex idx = model->index(i, 0);
            QVariant v = idx.data(ROLE_GROUP);
            if(!v.isValid()) {
                continue;
            }
            const GroupInfo &gi = v.value<GroupInfo>();
            if(m_tree->isExpanded(idx)) {
                expands.append(gi.name);
            }
        }
        QWoSetting::setSessionsGroupExpand("manageTab", expands);
    });
}

void QWoSessionManagerTab::scrollToSession(const QString &sessionName)
{
    if(sessionName.isEmpty()) {
        return;
    }
    QPointer<QWoSessionManagerTab> that(this);
    QTimer::singleShot(350, this, [=]() {
        if(that == nullptr || m_proxyModel == nullptr || m_tree == nullptr) {
            return;
        }
        m_proxyModel->treeWalk([=](const QModelIndex& idx) {
            if(idx.data(ROLE_GROUP).isValid()) {
                return true;
            }
            QString name = idx.data(Qt::DisplayRole).toString();
            if(name == sessionName) {
                QModelIndex pidx = idx.parent();
                if(pidx.isValid() && !m_tree->isExpanded(pidx)) {
                    m_tree->expand(pidx);
                }
                m_tree->scrollTo(idx);
                m_tree->clearSelection();
                m_tree->setCurrentIndex(idx);
                return false;
            }
            return true;
        });
    });
}

void QWoSessionManagerTab::editSessionLater(const QString &sessionName)
{
    QWoSessionProperty dlg(this);
    if(!dlg.setSession(sessionName)) {
        return;
    }
    scrollToSession(sessionName);
    QObject::connect(&dlg, SIGNAL(readyToConnect(QString,int)), this, SIGNAL(readyToConnect(QString,int)));
    dlg.exec();
    onRefreshAll();
    scrollToSession(dlg.lastSaveName());
}

bool QWoSessionManagerTab::handleTreeContextMenu(QContextMenuEvent *ev)
{
    QItemSelectionModel *sel = m_tree->selectionModel();
    QModelIndexList rows = sel->selectedRows();
    QList<HostInfo> hosts = selectedHosts();

    QMenu menu(this);

    if(rows.isEmpty()) {
        menu.addAction(QIcon("../private/skins/black/add2.png"), tr("New Session"), this, SLOT(onNewSession()));
        menu.addAction(QIcon("../private/skins/black/mkdir.png"), tr("New Group"), this, SLOT(onNewGroup()));
        menu.addSeparator();
        menu.addAction(QIcon("../private/skins/black/reload.png"), tr("Refresh"), this, SLOT(onRefreshAll()));
    }else if(rows.size() == 1) {
        QModelIndex idx = rows.first();
        QVariant groupVar = idx.data(ROLE_GROUP);
        if(groupVar.isValid()) {
            const GroupInfo gi = groupVar.value<GroupInfo>();
            const QString gName = gi.name;
            const QStringList allGroups = QWoSshConf::instance()->groupNameList();
            const int gIdx = allGroups.indexOf(gName);
            const bool canMoveUp = (gIdx > 0);
            const bool canMoveDown = (gIdx >= 0 && gIdx + 1 < allGroups.size());

            menu.addAction(QIcon("../private/skins/black/add2.png"), tr("New Session in Group"), this, SLOT(onNewSession()));
            menu.addAction(QIcon("../private/skins/black/mkdir.png"), tr("New Group"), this, SLOT(onNewGroup()));
            menu.addSeparator();
            QAction *actUp = menu.addAction(tr("Move Group Up"), this, [this, gName]() {
                if(QWoSshConf::instance()->moveGroupStep(gName, -1)) {
                    onRefreshAll();
                }
            });
            actUp->setEnabled(canMoveUp);
            QAction *actDown = menu.addAction(tr("Move Group Down"), this, [this, gName]() {
                if(QWoSshConf::instance()->moveGroupStep(gName, 1)) {
                    onRefreshAll();
                }
            });
            actDown->setEnabled(canMoveDown);
            QAction *actTop = menu.addAction(tr("Move Group to Top"), this, [this, gName]() {
                if(QWoSshConf::instance()->moveGroupStep(gName, -1000000)) {
                    onRefreshAll();
                }
            });
            actTop->setEnabled(canMoveUp);
            QAction *actBottom = menu.addAction(tr("Move Group to Bottom"), this, [this, gName]() {
                if(QWoSshConf::instance()->moveGroupStep(gName, 1000000)) {
                    onRefreshAll();
                }
            });
            actBottom->setEnabled(canMoveDown);
            menu.addSeparator();
            menu.addAction(QIcon("../private/skins/black/edit.png"), tr("Rename / Edit Group"), this, SLOT(onEditSelected()));
            menu.addAction(QIcon("../private/skins/black/delete.png"), tr("Delete Group"), this, SLOT(onDeleteSelected()));
        }else if(!hosts.isEmpty()) {
            const HostInfo &hi = hosts.first();
            if(hi.type == SshWithSftp) {
                menu.addAction(QIcon("../private/skins/black/ssh2.png"), tr("Connect (SSH)"), this, SLOT(onOpenSsh()));
                menu.addAction(QIcon("../private/skins/black/sftp.png"), tr("Open SFTP"), this, SLOT(onOpenSftp()));
            }else if(hi.type == SftpOnly) {
                menu.addAction(QIcon("../private/skins/black/sftp.png"), tr("Connect (SFTP)"), this, SLOT(onOpenSftp()));
            }else if(hi.type == Telnet) {
                menu.addAction(QIcon("../private/skins/black/telnet.png"), tr("Connect (Telnet)"), this, SLOT(onOpenTelnet()));
            }else if(hi.type == RLogin) {
                menu.addAction(QIcon("../private/skins/black/rlogin.png"), tr("Connect (RLogin)"), this, SLOT(onOpenRLogin()));
            }else if(hi.type == Mstsc) {
                menu.addAction(QIcon("../private/skins/black/mstsc2.png"), tr("Connect (RDP)"), this, SLOT(onOpenMstsc()));
            }else if(hi.type == Vnc) {
                menu.addAction(QIcon("../private/skins/black/vnc2.png"), tr("Connect (VNC)"), this, SLOT(onOpenVnc()));
            }else if(hi.type == WebBrowser) {
                const QString webTarget = hi.name;
                menu.addAction(QIcon("../private/skins/black/link.png"), tr("Open in Browser"), this, [this, webTarget]() {
                    emit readyToConnect(webTarget, EOT_WEB);
                });
            }
            if(m_activeTargets.contains(hi.name)) {
                menu.addAction(QIcon("../private/skins/black/select.png"), tr("Switch to Active Tab"), this, SLOT(onActivateExistingTab()));
            }
            menu.addSeparator();
            bool isFav = QWoSetting::isFavoriteSession(hi.name);
            menu.addAction(QIcon("../private/skins/black/mark.png"),
                           isFav ? tr("Remove from Favorites") : tr("Add to Favorites"),
                           this, SLOT(onToggleFavoriteSelected()));

            // Move to Group submenu
            QMenu *moveMenu = menu.addMenu(QIcon("../private/skins/black/folder.png"), tr("Move to Group"));
            QStringList groups = QWoSshConf::instance()->groupNameList();
            for(int g = 0; g < groups.size(); ++g) {
                QString gName = groups.at(g);
                QAction *act = moveMenu->addAction(gName);
                act->setCheckable(true);
                act->setChecked(hi.group == gName);
                QObject::connect(act, &QAction::triggered, this, [=]() {
                    QWoSshConf::instance()->moveServerToGroup(hi.name, gName);
                    onRefreshAll();
                });
            }
            moveMenu->addSeparator();
            QAction *actNewGrp = moveMenu->addAction(QIcon("../private/skins/black/add.png"), tr("New Group..."));
            QObject::connect(actNewGrp, &QAction::triggered, this, [=]() {
                QWoGroupInputDialog dlg(QString(), 0, this);
                QPointer<QWoGroupInputDialog> dlgPtr(&dlg);
                QString createdName;
                QObject::connect(&dlg, &QWoGroupInputDialog::apply, this, [&](const QString& name, int order) {
                    QWoSshConf::instance()->updateGroup(name, order);
                    createdName = name;
                    if(dlgPtr) {
                        dlgPtr->accept();
                    }
                });
                if(dlg.exec() == QDialog::Accepted && !createdName.isEmpty()) {
                    QWoSshConf::instance()->moveServerToGroup(hi.name, createdName);
                    onRefreshAll();
                }
            });

            menu.addSeparator();
            menu.addAction(QIcon("../private/skins/black/copy.png"), tr("Copy Host Address"), this, SLOT(onCopyHostAddress()));
            menu.addAction(QIcon("../private/skins/black/add2.png"), tr("Duplicate"), this, SLOT(onDuplicateSelected()));
            menu.addAction(QIcon("../private/skins/black/edit.png"), tr("Properties..."), this, SLOT(onEditSelected()));
            menu.addAction(QIcon("../private/skins/black/delete.png"), tr("Delete"), this, SLOT(onDeleteSelected()));
        }
    }else{
        // Multi-selection actions (WindTerm batch open & split open)
        if(!hosts.isEmpty()) {
            menu.addAction(QIcon("../private/skins/black/connect.png"),
                           tr("Open %1 Sessions in New Tabs").arg(hosts.size()),
                           this, SLOT(onOpenInDifferentTabs()));
            menu.addAction(QIcon("../private/skins/black/merge.png"),
                           tr("Open %1 Sessions in Same Tab (Split)").arg(hosts.size()),
                           this, SLOT(onOpenInSameTabSplit()));
            menu.addSeparator();
            menu.addAction(QIcon("../private/skins/black/mark.png"), tr("Toggle Favorites"), this, SLOT(onToggleFavoriteSelected()));

            QMenu *moveMenu = menu.addMenu(QIcon("../private/skins/black/folder.png"), tr("Move Selected to Group"));
            QStringList groups = QWoSshConf::instance()->groupNameList();
            for(int g = 0; g < groups.size(); ++g) {
                QString gName = groups.at(g);
                QAction *act = moveMenu->addAction(gName);
                QObject::connect(act, &QAction::triggered, this, [=]() {
                    for(int k = 0; k < hosts.size(); ++k) {
                        QWoSshConf::instance()->moveServerToGroup(hosts.at(k).name, gName);
                    }
                    onRefreshAll();
                });
            }
            menu.addSeparator();
        }
        menu.addAction(QIcon("../private/skins/black/delete.png"), tr("Delete Selected"), this, SLOT(onDeleteSelected()));
    }

    menu.addSeparator();
    if(m_model == m_listModel) {
        menu.addAction(QIcon("../private/skins/black/tree.png"), tr("Show Tree Mode"), this, SLOT(onSwitchTreeListMode()));
    }else{
        menu.addAction(QIcon("../private/skins/black/list.png"), tr("Show List Mode"), this, SLOT(onSwitchTreeListMode()));
        menu.addAction(tr("Expand All"), this, SLOT(onExpandAll()));
        menu.addAction(tr("Collapse All"), this, SLOT(onCollapseAll()));
    }

    menu.exec(ev->globalPos());
    return true;
}

QList<HostInfo> QWoSessionManagerTab::selectedHosts() const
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

QString QWoSessionManagerTab::currentSelectedGroup() const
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

void QWoSessionManagerTab::connectHost(const HostInfo &hi)
{
    if(!hi.isValid()) {
        return;
    }
    switch(hi.type) {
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
