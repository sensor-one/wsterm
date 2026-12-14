/*******************************************************************************************
*
* Open-source WindTerm-style flexible sidebar container for FOSTerm (derived from WoTerm).
* Licensed under the Apache License, Version 2.0.
*
*******************************************************************************************/

#include "qwosidedockcontainer.h"

#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QStackedWidget>
#include <QTabWidget>
#include <QTabBar>
#include <QToolButton>
#include <QPushButton>
#include <QLabel>
#include <QMenu>
#include <QAction>

QWoSideDockContainer::QWoSideDockContainer(bool isRightSide, QWidget *parent)
    : QWidget(parent)
    , m_isRightSide(isRightSide)
{
    setObjectName(isRightSide ? QStringLiteral("rightSideDockContainer") : QStringLiteral("leftSideDockContainer"));

    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->setContentsMargins(2, 2, 2, 2);
    layout->setSpacing(2);

    // Compact WindTerm-style panel chooser bar
    QHBoxLayout *bar = new QHBoxLayout();
    bar->setContentsMargins(2, 0, 2, 0);
    bar->setSpacing(3);

    m_btnSelectPanels = new QToolButton(this);
    m_btnSelectPanels->setObjectName("sessionToolBtn");
    m_btnSelectPanels->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_btnSelectPanels->setIcon(QIcon("../private/skins/black/layout.png"));
    m_btnSelectPanels->setIconSize(QSize(14, 14));
    m_btnSelectPanels->setText(tr("Panels"));
    m_btnSelectPanels->setToolTip(tr("Choose which panels are shown in this sidebar"));
    m_btnSelectPanels->setPopupMode(QToolButton::InstantPopup);
    m_btnSelectPanels->setFixedHeight(22);

    m_panelMenu = new QMenu(m_btnSelectPanels);
    QObject::connect(m_panelMenu, SIGNAL(aboutToShow()), this, SLOT(onMenuAboutToShow()));
    m_btnSelectPanels->setMenu(m_panelMenu);

    m_btnMoveOpposite = new QToolButton(this);
    m_btnMoveOpposite->setObjectName("sessionToolBtn");
    m_btnMoveOpposite->setIcon(QIcon(m_isRightSide ? "../private/skins/black/back.png" : "../private/skins/black/forward.png"));
    m_btnMoveOpposite->setIconSize(QSize(13, 13));
    m_btnMoveOpposite->setFixedSize(22, 22);
    m_btnMoveOpposite->setToolTip(m_isRightSide ? tr("Move current panel to Left Sidebar") : tr("Move current panel to Right Sidebar"));
    m_btnMoveOpposite->setEnabled(false);

    bar->addWidget(m_btnSelectPanels);
    bar->addStretch(1);
    bar->addWidget(m_btnMoveOpposite);
    layout->addLayout(bar);

    m_bodyStack = new QStackedWidget(this);

    m_emptyPage = new QWidget(m_bodyStack);
    QVBoxLayout *emptyLay = new QVBoxLayout(m_emptyPage);
    emptyLay->setContentsMargins(12, 24, 12, 24);
    emptyLay->setSpacing(10);
    emptyLay->addStretch(1);

    QLabel *lblEmpty = new QLabel(tr("No panel assigned to this sidebar."), m_emptyPage);
    lblEmpty->setWordWrap(true);
    lblEmpty->setAlignment(Qt::AlignCenter);
    emptyLay->addWidget(lblEmpty);

    m_btnEmptyChoose = new QPushButton(tr("Select Panels..."), m_emptyPage);
    m_btnEmptyChoose->setMaximumWidth(150);
    QObject::connect(m_btnEmptyChoose, &QPushButton::clicked, this, [this]() {
        if(m_btnSelectPanels) {
            m_btnSelectPanels->showMenu();
        }
    });
    emptyLay->addWidget(m_btnEmptyChoose, 0, Qt::AlignHCenter);
    emptyLay->addStretch(2);

    m_tabs = new QTabWidget(m_bodyStack);
    m_tabs->setObjectName("sessionSideTabs");
    m_tabs->setDocumentMode(true);
    m_tabs->setMovable(true);

    m_bodyStack->addWidget(m_emptyPage);
    m_bodyStack->addWidget(m_tabs);
    layout->addWidget(m_bodyStack, 1);

    QObject::connect(m_btnMoveOpposite, SIGNAL(clicked()), this, SLOT(onMoveOppositeClicked()));
    QObject::connect(m_tabs, SIGNAL(currentChanged(int)), this, SLOT(onTabCurrentChanged(int)));
    if(m_tabs->tabBar()) {
        QObject::connect(m_tabs->tabBar(), &QTabBar::tabMoved, this, [this](int, int) {
            emit currentPanelChanged(currentPanelId());
        });
    }

    syncViewState();
}

QWoSideDockContainer::~QWoSideDockContainer()
{
}

void QWoSideDockContainer::setAvailablePanels(const QList<PanelMeta> &panels)
{
    m_availablePanels = panels;
}

void QWoSideDockContainer::setOtherSidePanelIds(const QStringList &ids)
{
    m_otherSidePanelIds = ids;
}

int QWoSideDockContainer::indexOfPanel(const QString &id) const
{
    if(m_tabs == nullptr) {
        return -1;
    }
    for(int i = 0; i < m_tabs->count(); ++i) {
        QWidget *w = m_tabs->widget(i);
        if(w && w->property("windSidePanelId").toString() == id) {
            return i;
        }
    }
    return -1;
}

void QWoSideDockContainer::addPanel(const QString &id, const QString &title, const QString &iconPath, QWidget *widget)
{
    if(m_tabs == nullptr || widget == nullptr || id.isEmpty()) {
        return;
    }
    int existing = indexOfPanel(id);
    if(existing >= 0) {
        m_tabs->setCurrentIndex(existing);
        syncViewState();
        return;
    }
    widget->setProperty("windSidePanelId", id);
    widget->setVisible(true);
    int idx = m_tabs->addTab(widget, iconPath.isEmpty() ? QIcon() : QIcon(iconPath), title);
    m_tabs->setCurrentIndex(idx);
    syncViewState();
}

QWidget *QWoSideDockContainer::takePanel(const QString &id, QWidget *newParent)
{
    int idx = indexOfPanel(id);
    if(idx < 0 || m_tabs == nullptr) {
        return nullptr;
    }
    QWidget *w = m_tabs->widget(idx);
    m_tabs->removeTab(idx);
    if(w) {
        w->setParent(newParent);
        w->hide();
    }
    syncViewState();
    return w;
}

void QWoSideDockContainer::takeAllPanels(QWidget *newParent)
{
    if(m_tabs == nullptr) {
        return;
    }
    while(m_tabs->count() > 0) {
        QWidget *w = m_tabs->widget(0);
        m_tabs->removeTab(0);
        if(w) {
            w->setParent(newParent);
            w->hide();
        }
    }
    syncViewState();
}

bool QWoSideDockContainer::hasPanel(const QString &id) const
{
    return indexOfPanel(id) >= 0;
}

QStringList QWoSideDockContainer::panelIds() const
{
    QStringList ids;
    if(m_tabs == nullptr) {
        return ids;
    }
    for(int i = 0; i < m_tabs->count(); ++i) {
        QWidget *w = m_tabs->widget(i);
        if(w) {
            QString id = w->property("windSidePanelId").toString();
            if(!id.isEmpty()) {
                ids.append(id);
            }
        }
    }
    return ids;
}

QString QWoSideDockContainer::currentPanelId() const
{
    if(m_tabs == nullptr) {
        return QString();
    }
    QWidget *w = m_tabs->currentWidget();
    return w ? w->property("windSidePanelId").toString() : QString();
}

void QWoSideDockContainer::setCurrentPanel(const QString &id)
{
    int idx = indexOfPanel(id);
    if(idx >= 0 && m_tabs) {
        m_tabs->setCurrentIndex(idx);
    }
}

void QWoSideDockContainer::syncViewState()
{
    bool hasAny = (m_tabs != nullptr && m_tabs->count() > 0);
    if(m_bodyStack) {
        m_bodyStack->setCurrentWidget(hasAny ? static_cast<QWidget*>(m_tabs.data()) : m_emptyPage.data());
    }
    if(m_btnMoveOpposite) {
        m_btnMoveOpposite->setEnabled(hasAny);
    }
}

void QWoSideDockContainer::onMenuAboutToShow()
{
    if(m_panelMenu == nullptr) {
        return;
    }
    m_panelMenu->clear();

    for(int i = 0; i < m_availablePanels.size(); ++i) {
        const PanelMeta &meta = m_availablePanels.at(i);
        const bool inThisSide = hasPanel(meta.id);
        QString label = meta.title;
        if(!inThisSide && m_otherSidePanelIds.contains(meta.id)) {
            label += m_isRightSide ? tr(" (Left)") : tr(" (Right)");
        }
        QAction *act = m_panelMenu->addAction(label);
        act->setCheckable(true);
        act->setChecked(inThisSide);
        if(!meta.iconPath.isEmpty()) {
            act->setIcon(QIcon(meta.iconPath));
        }
        QString id = meta.id;
        QObject::connect(act, &QAction::triggered, this, [this, id](bool checked) {
            emit panelToggleRequested(id, checked);
        });
    }

    QString curId = currentPanelId();
    m_panelMenu->addSeparator();
    if(!curId.isEmpty()) {
        QAction *actMove = m_panelMenu->addAction(
            m_isRightSide ? tr("Move current panel to Left Sidebar") : tr("Move current panel to Right Sidebar"));
        QObject::connect(actMove, &QAction::triggered, this, [this, curId]() {
            emit movePanelToOppositeRequested(curId);
        });
    }
    QAction *actSwap = m_panelMenu->addAction(tr("Swap Left && Right Sidebars"));
    QObject::connect(actSwap, &QAction::triggered, this, [this]() {
        emit swapSidebarsRequested();
    });
}

void QWoSideDockContainer::onMoveOppositeClicked()
{
    QString curId = currentPanelId();
    if(!curId.isEmpty()) {
        emit movePanelToOppositeRequested(curId);
    }
}

void QWoSideDockContainer::onTabCurrentChanged(int idx)
{
    Q_UNUSED(idx);
    syncViewState();
    emit currentPanelChanged(currentPanelId());
}
