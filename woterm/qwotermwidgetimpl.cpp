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

#include "qwotermwidgetimpl.h"
#include "qwotermwidget.h"
#include <qkxtermitem.h>
#include "qwoglobal.h"
#include "qwoshower.h"
#include "qwosshconf.h"
#include "qwomainwindow.h"
#include "qwoevent.h"
#include "qwocommandlineinput.h"
#include "qwoutils.h"
#include "qkxmessagebox.h"
#include "qwosessionproperty.h"
#include "qwounioninputitem.h"
#include "qwocommanddispatch.h"
#include "qkxver.h"

#include <QCloseEvent>
#include <QApplication>
#include <QMenu>
#include <QLineEdit>
#include <QTabBar>
#include <QVBoxLayout>
#include <QSplitter>
#include <QStyle>


QWoTermWidgetImpl::QWoTermWidgetImpl(const QString& target, int gid, QTabBar *tab, QWidget *parent)
    : QWoShowerWidget(target, eTerm, parent)
    , m_gid(gid)
    , m_tab(tab)
    , m_closing(false)
    , m_initialized(false)
{
    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->setMargin(0);
    layout->setSpacing(0);
    setLayout(layout);
    m_root = new QSplitter(this);
    m_root->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    layout->addWidget(m_root);
    m_termRoot = new QSplitter(this);
    m_termRoot->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    m_root->addWidget(m_termRoot);
    m_root->setStretchFactor(1, 1);
    m_root->setChildrenCollapsible(false);
    m_termRoot->setHandleWidth(1);
    m_termRoot->setOpaqueResize(false);
    m_termRoot->setChildrenCollapsible(false);
    QObject::connect(m_termRoot, SIGNAL(destroyed(QObject*)), this, SLOT(onRootSplitterDestroy()));

    m_termRoot->installEventFilter(this);

    setAutoFillBackground(true);
    QPalette pal;
    QColor clr = Qt::gray;
    pal.setColor(QPalette::Background, clr);
    pal.setColor(QPalette::Window, clr);
    setPalette(pal);

    QMetaObject::invokeMethod(this, "init", Qt::QueuedConnection);
}

QWoTermWidgetImpl::~QWoTermWidgetImpl()
{
    m_closing = true;
    if(m_termRoot) {
        m_termRoot->disconnect(this);
        m_termRoot->removeEventFilter(this);
    }
}

void QWoTermWidgetImpl::setTargetName(const QString &target)
{
    const QString previous = targetName();
    QWoShowerWidget::setTargetName(target);
    if(previous == target) {
        return;
    }
    if(isRemoteSession()) {
        renameRemotePanes(previous, target);
    }else if(auto *primary = m_terms.value(0).data()) {
        primary->m_target = target;
        resetTabText();
    }
}

bool QWoTermWidgetImpl::renameRemotePanes(const QString &oldName, const QString &newName)
{
    bool changed = false;
    for(const auto &pane : m_terms) {
        if(!pane || pane->termType() != QWoTermWidget::ETTRemoteTarget || pane->target() != oldName) {
            continue;
        }
        pane->m_target = newName;
        const QString label = pane->termName();
        if(label.endsWith(":" + oldName)) {
            const QString updated = label.left(label.size() - oldName.size()) + newName;
            pane->setTermName(updated);
            if(pane->objectName() == label) {
                pane->setObjectName(updated);
            }
        }
        changed = true;
    }
    if(changed) {
        resetTabText();
    }
    return changed;
}

void QWoTermWidgetImpl::joinToVertical(const QString &target)
{
    if(m_terms.isEmpty()) {
        return;
    }
    m_terms.last()->splitWidget(target, QWoUtils::gid(), true);
}

void QWoTermWidgetImpl::joinToHorizontal(int row, const QString &target)
{
    if(m_terms.isEmpty()) {
        return;
    }
    if(row >= m_terms.length() || row < 0) {
        m_terms.last()->splitWidget(target, QWoUtils::gid(), false);
        return;
    }
    m_terms.at(row)->splitWidget(target, QWoUtils::gid(), false);
}

void QWoTermWidgetImpl::attachBy(QWoTermWidget *term)
{
    if(m_terms.isEmpty()) {
        return;
    }
    QWoTermWidget *termHit = nullptr;
    int vmin = 0;
    for(auto it = m_terms.begin(); it != m_terms.end(); it++) {
        QWoTermWidget *term = *it;
        if(term == nullptr) {
            continue;
        }
        QRect rt = term->rect();
        int v = rt.width() * rt.height();
        if(v > vmin) {
            vmin = v;
            termHit = term;
        }
    }
    if(termHit == nullptr) {
        for(auto it = m_terms.begin(); it != m_terms.end(); ++it) {
            if(*it != nullptr) {
                termHit = *it;
                break;
            }
        }
    }
    if(termHit == nullptr) {
        return;
    }
    QRect rt = termHit->rect();
    bool vertical = rt.height() > rt.width();
    termHit->attachWidget(term, vertical);
    QMetaObject::invokeMethod(this, "openInput", Qt::QueuedConnection);
}

void QWoTermWidgetImpl::adoptPanesFrom(QWoTermWidgetImpl *source)
{
    // Move the splitter intact so nested splits keep their positions and sizes.
    m_initialized = true;
    m_id = source->m_id;
    m_termRoot->disconnect(this);
    delete m_termRoot.data();
    m_termRoot = source->m_termRoot;
    source->m_termRoot = nullptr;
    m_termRoot->disconnect(source);
    m_termRoot->removeEventFilter(source);
    m_root->addWidget(m_termRoot);
    m_termRoot->installEventFilter(this);
    connect(m_termRoot, &QObject::destroyed, this, &QWoTermWidgetImpl::onRootSplitterDestroy);
    m_terms.swap(source->m_terms);
    for(auto pane : m_terms) {
        if(pane) {
            QObject::disconnect(pane, nullptr, source, nullptr);
            pane->setImplementWidget(this);
            onTermAttached(pane);
        }
    }
    setLastFocusWidget(m_terms.value(0));
    updateSplitPaneFocusVisuals();
    m_termRoot->show();
    if(m_terms.size() > 1 && source->m_input) {
        openInput();
    }
}

void QWoTermWidgetImpl::setForCreated(QWoTermWidget *term)
{
    if(term == nullptr || m_termRoot == nullptr) {
        return;
    }
    m_inject = nullptr;
    m_initialized = true;
    term->setParent(m_termRoot);
    term->setImplementWidget(this);
    m_termRoot->addWidget(term);
    term->show();
    term->setUpdatesEnabled(true);
    addToList(term);
    setLastFocusWidget(term);
    updateSplitPaneFocusVisuals();
    if(QKxTermItem *ti = term->termItem()) {
        ti->updateTermSize();
    }
}

QList<QPointer<QWoTermWidget> > QWoTermWidgetImpl::termAll()
{
    return m_terms;
}

int QWoTermWidgetImpl::termCount()
{
    return m_terms.length();
}

void QWoTermWidgetImpl::openInput()
{
    if(m_input == nullptr) {
        m_input = new QWoUnionInputItem(this);
        QObject::connect(m_input, SIGNAL(inputArrived(QString)), this, SLOT(onUnionInputArrived(QString)));
        m_input->show();
    }
    resetUnionInput();
}

void QWoTermWidgetImpl::closeInput()
{
    if(m_input) {
        m_input->deleteLater();
    }
}

void QWoTermWidgetImpl::updateSplitPaneFocusVisuals()
{
    const bool multiPane = (m_terms.size() > 1);
    QWidget *focused = lastFocusWidget();
    if(multiPane && focused == nullptr && !m_terms.isEmpty()) {
        focused = m_terms.first().data();
    }
    for(int i = 0; i < m_terms.size(); ++i) {
        QWoTermWidget *pane = m_terms.at(i).data();
        if(pane == nullptr) {
            continue;
        }
        const QString wantState = multiPane
            ? ((pane == focused) ? QStringLiteral("active") : QStringLiteral("inactive"))
            : QString();
        if(pane->property("splitFocusState").toString() != wantState) {
            pane->setProperty("splitFocusState", wantState);
            if(QStyle *st = pane->style()) {
                st->unpolish(pane);
                st->polish(pane);
            }
            pane->update();
        }
    }
}

QWoShowerWidget::ETabConnectionState QWoTermWidgetImpl::tabConnectionState() const
{
    auto mapTermState = [](QWoTermWidget *tw) -> ETabConnectionState {
        if(tw == nullptr) {
            return eTabStateConnecting;
        }
        switch(tw->connectionState()) {
        case QWoTermWidget::ECS_Connected:
            return eTabStateConnected;
        case QWoTermWidget::ECS_Disconnected:
            return eTabStateDisconnected;
        case QWoTermWidget::ECS_Connecting:
            return eTabStateConnecting;
        case QWoTermWidget::ECS_None:
        default:
            return eTabStateNone;
        }
    };

    if(m_terms.isEmpty()) {
        if(m_inject != nullptr) {
            return mapTermState(m_inject);
        }
        return eTabStateConnecting;
    }

    int total = 0;
    int connecting = 0;
    int disconnected = 0;
    for(int i = 0; i < m_terms.size(); ++i) {
        QWoTermWidget *tw = m_terms.at(i);
        if(tw == nullptr) {
            continue;
        }
        QWoTermWidget::EConnectionState st = tw->connectionState();
        if(st == QWoTermWidget::ECS_None) {
            continue;
        }
        total++;
        if(st == QWoTermWidget::ECS_Disconnected) {
            disconnected++;
        }else if(st == QWoTermWidget::ECS_Connecting) {
            connecting++;
        }
    }
    if(total == 0) {
        return eTabStateConnecting;
    }
    if(disconnected == total) {
        return eTabStateDisconnected;
    }
    if(disconnected > 0) {
        return eTabStatePartialDisconnected;
    }
    if(connecting > 0) {
        return eTabStateConnecting;
    }
    return eTabStateConnected;
}

void QWoTermWidgetImpl::closeEvent(QCloseEvent *event)
{
    emit aboutToClose(event);
    if(event->isAccepted()) {
        return;
    }
    QWidget::closeEvent(event);
}

bool QWoTermWidgetImpl::handleTabMouseEvent(QMouseEvent *ev)
{
    return false;
}

void QWoTermWidgetImpl::handleTabContextMenu(QMenu *menu)
{
    menu->addAction(QIcon("../private/skins/black/merge.png"), tr("Merge the right tab"), this, SLOT(onMergeTheRightTabTriggered()));
    if(m_terms.length() > 1) {
        menu->addAction(QIcon("../private/skins/black/seperate.png"), tr("Restore to separate tabs"), this, SLOT(onSeperateChildWindowTriggered()));
    }
}

bool QWoTermWidgetImpl::handleCustomProperties()
{
    if(!QWoShowerWidget::handleCustomProperties()) {
        return false;
    }
    for(int i = 0; i < m_terms.length(); i++) {
        QWidget *w = m_terms.at(i);
        QMetaObject::invokeMethod(w, "initCustom", Qt::QueuedConnection);
    }
    return true;
}

void QWoTermWidgetImpl::updateEnable(bool on)
{
    for(auto it = m_terms.begin(); it != m_terms.end(); it++) {
        QWoTermWidget *term = *it;
        if(term == nullptr) {
            continue;
        }
        term->setUpdatesEnabled(on);
    }
}

bool QWoTermWidgetImpl::eventFilter(QObject *watched, QEvent *ev)
{
    QEvent::Type type = ev->type();
    if(type == QEvent::Resize) {
        QSplitter *obj = qobject_cast<QSplitter*>(watched);
        if(obj == m_termRoot && m_input) {
            resetUnionInput();
        }
    }
    return QWoShowerWidget::eventFilter(watched, ev);
}

QWoShowerWidget::EHistoryFileState QWoTermWidgetImpl::historyFileState()
{
    QWoTermWidget *term = qobject_cast<QWoTermWidget*>(lastFocusWidget());
    if(term == nullptr) {
        for(auto it = m_terms.begin(); it != m_terms.end(); ++it) {
            if(*it != nullptr) {
                term = *it;
                break;
            }
        }
    }
    if(term == nullptr || !term->hasHistoryFile()) {
        return eNoFile;
    }

    for(auto it = m_terms.begin(); it != m_terms.end(); it++) {
        QWoTermWidget *term = qobject_cast<QWoTermWidget*>(*it);
        if(term == nullptr || !term->hasHistoryFile()) {
            return eOtherNoFile;
        }
    }
    return eAllHasFiles;
}

void QWoTermWidgetImpl::outputHistoryToFile()
{
    QWoTermWidget *term = qobject_cast<QWoTermWidget*>(lastFocusWidget());
    if(term == nullptr) {
        for(auto it = m_terms.begin(); it != m_terms.end(); ++it) {
            if(*it != nullptr) {
                term = *it;
                break;
            }
        }
    }
    if(term == nullptr) {
        return;
    }
    term->outputHistoryToFile();
}

void QWoTermWidgetImpl::stopOutputHistoryToFile(bool all)
{
    if(!all) {
        QWoTermWidget *term = qobject_cast<QWoTermWidget*>(lastFocusWidget());
        if(term == nullptr) {
            for(auto it = m_terms.begin(); it != m_terms.end(); ++it) {
                if(*it != nullptr) {
                    term = *it;
                    break;
                }
            }
        }
        if(term == nullptr) {
            return;
        }
        term->stopOutputHistoryFile();
        return;
    }
    for(auto it = m_terms.begin(); it != m_terms.end(); it++) {
        QWoTermWidget *term = qobject_cast<QWoTermWidget*>(*it);
        if(term == nullptr) {
            continue;
        }
        term->stopOutputHistoryFile();
    }
}

void QWoTermWidgetImpl::addAssistant(QWidget *w, bool first)
{
    m_root->insertWidget(first ? 0 : -1, w);
    QList<int> ls;
    int width = m_root->width();
    int cnt = m_root->count();
    int left = width / cnt / 2;
    int right = width - left;
    ls << left;
    for(int i = 0; i < cnt - 1; i++) {
        ls << right / (cnt - 1);
    }
    for(int i = 0; i < m_root->count(); i++) {
        m_root->setStretchFactor(i, 1);
    }
    m_root->setSizes(ls);
}

void QWoTermWidgetImpl::onRootSplitterDestroy()
{
    if(m_closing) {
        return;
    }
    m_closing = true;
    auto *shower = qobject_cast<QWoShower*>(parentWidget());
    if(!shower && QWoMainWindow::instance()) {
        shower = QWoMainWindow::shower();
    }
    if(shower) {
        shower->detachAndCloseWidget(this);
    }else{
        deleteLater();
    }
}

void QWoTermWidgetImpl::onUnionInputArrived(const QString &cmd)
{
    for(auto it = m_terms.begin(); it != m_terms.end(); it++) {
        QWoTermWidget *term = *it;
        if(term == nullptr) {
            continue;
        }
        const QWoTermWidget::EConnectionState st = term->connectionState();
        if(st == QWoTermWidget::ECS_Disconnected || st == QWoTermWidget::ECS_Connecting) {
            continue;
        }
        term->sendInput(WoCommandDispatch::encodeForCodec(cmd, term->currentTextCodec()));
    }
}

void QWoTermWidgetImpl::onMergeTheRightTabTriggered()
{
    QMetaObject::invokeMethod(QWoMainWindow::shower(), "mergeFromRightTabFor", Qt::QueuedConnection, Q_ARG(QWoShowerWidget*, this));
}

void QWoTermWidgetImpl::onSeperateChildWindowTriggered()
{
    QMetaObject::invokeMethod(QWoMainWindow::shower(), "seperateToRightTabFor", Qt::QueuedConnection, Q_ARG(QWoShowerWidget*, this));
}

void QWoTermWidgetImpl::init()
{
    if(m_initialized || !m_terms.isEmpty()) {
        return;
    }
    m_initialized = true;
    QWoTermWidget *term = m_inject;
    m_inject = nullptr;
    if(term == nullptr) {
        term = createTermWidget(m_target, m_gid, m_termRoot);
    }else{
        term->setParent(m_termRoot);
        term->setImplementWidget(this);
        addToList(term);
    }
    m_termRoot->addWidget(term);
    term->show();
    term->setUpdatesEnabled(true);
    setLastFocusWidget(term);
}

QMap<QString, QString> QWoTermWidgetImpl::collectUnsafeCloseMessage()
{
    QMap<QString, QString> all;
    for(int i = 0; i < m_terms.length(); i++) {
        QWoTermWidget *term = m_terms.at(i);
        QList<QString> msgs = term->collectUnsafeCloseMessage();
        if(!msgs.isEmpty()){
            all.insert(term->termName(), msgs.join("\r\n"));
        }
    }
    return all;
}

void QWoTermWidgetImpl::broadcastMessage(int type, QVariant msg)
{
    for(int i = 0; i < m_terms.count(); i++) {
        QWoTermWidget *term = m_terms.at(i);
        if(term) {
           // term->onBroadcastMessage(type, msg);
        }
    }
}

void QWoTermWidgetImpl::onTermAttached(QWoTermWidget *term)
{
    Q_UNUSED(term);
}

void QWoTermWidgetImpl::addToList(QWoTermWidget *w)
{
    if(w == nullptr || m_terms.contains(w)) {
        return;
    }
    m_terms.append(w);
    onTermAttached(w);
    resetTabText();
    updateSplitPaneFocusVisuals();
    if(QWoMainWindow *mw = QWoMainWindow::instance()) {
        mw->refreshTabVisualState(this);
        mw->updateStatusBarInfo();
    }
}

void QWoTermWidgetImpl::removeFromList(QWoTermWidget *w)
{
    m_terms.removeOne(w);
    resetTabText();
    updateSplitPaneFocusVisuals();

    if(m_terms.length() <= 1 && m_input) {
        m_input->deleteLater();
    }
    if(QWoMainWindow *mw = QWoMainWindow::instance()) {
        mw->refreshTabVisualState(this);
        mw->updateStatusBarInfo();
    }
}

void QWoTermWidgetImpl::resetTabText()
{
    if(m_terms.isEmpty()) {
        return;
    }
    const QString primaryTarget = m_terms.at(0)->target();
    QString title = primaryTarget;
    if(m_terms.length() > 1) {
        title.append("*");
    }
    setTabText(title);

    QString tip = primaryTarget;
    const HostInfo hi = QWoSshConf::instance()->find(primaryTarget);
    if(hi.isValid() && !hi.host.isEmpty()) {
        QString proto;
        switch(hi.type) {
        case SshWithSftp: proto = QStringLiteral("SSH"); break;
        case SftpOnly:    proto = QStringLiteral("SFTP"); break;
        case Telnet:      proto = QStringLiteral("Telnet"); break;
        case RLogin:      proto = QStringLiteral("RLogin"); break;
        case Mstsc:       proto = QStringLiteral("RDP"); break;
        case Vnc:         proto = QStringLiteral("VNC"); break;
        case SerialPort:  proto = QStringLiteral("Serial"); break;
        case WebBrowser:  proto = QStringLiteral("Web"); break;
        default: break;
        }
        QString endpoint = hi.host;
        if(!hi.user.isEmpty()) {
            endpoint = hi.user + QLatin1Char('@') + endpoint;
        }
        if(hi.port > 0) {
            endpoint += QLatin1Char(':') + QString::number(hi.port);
        }
        tip = proto.isEmpty() ? primaryTarget : QStringLiteral("%1 (%2)").arg(primaryTarget, proto);
        tip += QLatin1Char('\n') + endpoint;
    }
    if(m_terms.length() > 1) {
        tip += QLatin1Char('\n') + tr("Split panes: %1").arg(m_terms.length());
    }
    if(m_tab) {
        for(int i = 0; i < m_tab->count(); ++i) {
            QVariant data = m_tab->tabData(i);
            if(data.value<QWoTermWidgetImpl*>() == this) {
                m_tab->setTabToolTip(i, tip);
            }
        }
    }
}

void QWoTermWidgetImpl::setTabText(const QString &title)
{
    QString finalTitle = title;
    if(QWoMainWindow *mw = QWoMainWindow::instance()) {
        if(mw->isTabNotified(this)) {
            const QString badgePrefix = QString(QChar(0x25CF)) + QLatin1Char(' ');
            if(!finalTitle.startsWith(badgePrefix)) {
                finalTitle.prepend(badgePrefix);
            }
        }
    }
    for(int i = 0; i < m_tab->count(); i++){
        QVariant data = m_tab->tabData(i);
        QWoTermWidgetImpl *impl = data.value<QWoTermWidgetImpl*>();
        if(impl == this){
            m_tab->setTabText(i, finalTitle);
        }
    }
}

bool QWoTermWidgetImpl::event(QEvent *e)
{
    QEvent::Type t = e->type();
    if(t == QWoEvent::EventType) {
        for(int i = 0; i < m_terms.count(); i++) {
            QWoTermWidget *term = m_terms.at(i);
            QCoreApplication::sendEvent(term, e);
        }
        return false;
    }
    return QWoShowerWidget::event(e);
}

void QWoTermWidgetImpl::resetUnionInput()
{
    if(m_input == nullptr || m_termRoot == nullptr) {
        return;
    }
    QRect rt = m_termRoot->rect();
    int bh = m_input->height();
    int bw = m_termRoot->width();
    int y = rt.height() - bh;
    QRect crt(0, rt.height() - bh, rt.width(), bh);
    QPoint pt = m_termRoot->mapTo(this, crt.topLeft());
    crt.moveTo(pt);
    m_input->setGeometry(crt);
    m_input->raise();
}
