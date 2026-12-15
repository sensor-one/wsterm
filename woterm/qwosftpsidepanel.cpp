/*******************************************************************************************
*
* Open-source SFTP side panel dock widget for FOSTerm (derived from WoTerm).
* Licensed under the Apache License, Version 2.0.
*
*******************************************************************************************/

#include "qwosftpsidepanel.h"
#include "qwosftpwidget.h"
#include "qwosetting.h"

#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QToolButton>
#include <QPushButton>
#include <QStackedWidget>
#include <QIcon>

QWoSftpSidePanel::QWoSftpSidePanel(QWidget *parent)
    : QWidget(parent)
    , m_activeGid(0)
    , m_panelActive(false)
{
    setObjectName("sftpSidePanel");

    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->setContentsMargins(4, 4, 4, 4);
    layout->setSpacing(4);

    QHBoxLayout *header = new QHBoxLayout();
    header->setContentsMargins(2, 0, 2, 0);
    header->setSpacing(2);

    m_sessionLabel = new QLabel(tr("No active SSH session"), this);
    m_sessionLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);

    m_btnPopout = new QToolButton(this);
    m_btnPopout->setObjectName("sessionToolBtn");
    m_btnPopout->setIcon(QIcon("../private/skins/black/sftp.png"));
    m_btnPopout->setIconSize(QSize(14, 14));
    m_btnPopout->setFixedSize(22, 22);
    m_btnPopout->setToolTip(tr("Open in standalone SFTP tab"));
    m_btnPopout->setEnabled(false);

    m_btnDisconnect = new QToolButton(this);
    m_btnDisconnect->setObjectName("sessionToolBtn");
    m_btnDisconnect->setIcon(QIcon("../private/skins/black/close.png"));
    m_btnDisconnect->setIconSize(QSize(14, 14));
    m_btnDisconnect->setFixedSize(22, 22);
    m_btnDisconnect->setToolTip(tr("Disconnect sidebar SFTP"));
    m_btnDisconnect->setEnabled(false);

    header->addWidget(m_sessionLabel, 1);
    header->addWidget(m_btnPopout);
    header->addWidget(m_btnDisconnect);
    layout->addLayout(header);

    m_stack = new QStackedWidget(this);
    m_emptyWidget = new QWidget(m_stack);
    QVBoxLayout *emptyLayout = new QVBoxLayout(m_emptyWidget);
    emptyLayout->setContentsMargins(12, 24, 12, 24);
    emptyLayout->setSpacing(10);
    emptyLayout->addStretch(1);

    m_emptyLabel = new QLabel(tr("Open or switch to an SSH tab to browse remote files via SFTP."), m_emptyWidget);
    m_emptyLabel->setWordWrap(true);
    m_emptyLabel->setAlignment(Qt::AlignCenter);
    emptyLayout->addWidget(m_emptyLabel);

    m_btnEmptyAction = new QPushButton(tr("Connect SFTP"), m_emptyWidget);
    m_btnEmptyAction->setMaximumWidth(150);
    m_btnEmptyAction->setVisible(false);
    emptyLayout->addWidget(m_btnEmptyAction, 0, Qt::AlignHCenter);
    emptyLayout->addStretch(2);

    m_stack->addWidget(m_emptyWidget);
    layout->addWidget(m_stack, 1);

    QObject::connect(m_btnPopout, SIGNAL(clicked()), this, SLOT(onPopoutClicked()));
    QObject::connect(m_btnDisconnect, SIGNAL(clicked()), this, SLOT(onDisconnectClicked()));
    QObject::connect(m_btnEmptyAction, SIGNAL(clicked()), this, SLOT(onEmptyActionClicked()));
}

QWoSftpSidePanel::~QWoSftpSidePanel()
{
}

QString QWoSftpSidePanel::panelKey(const QString &target, int gid)
{
    return QString("%1#%2").arg(gid).arg(target);
}

void QWoSftpSidePanel::setPanelActive(bool active)
{
    m_panelActive = active;
    if(m_panelActive) {
        ensureCurrentPanel(false);
    }
}

void QWoSftpSidePanel::setActiveSshSession(const QString &target, int gid, QObject *owner)
{
    m_activeTarget = target;
    m_activeGid = gid;

    if(!target.isEmpty() && owner != nullptr) {
        QString key = panelKey(target, gid);
        if(m_owners.value(key) != owner) {
            if(m_ownerConns.contains(key)) {
                QObject::disconnect(m_ownerConns.take(key));
            }
            m_owners.insert(key, owner);
            QMetaObject::Connection conn = QObject::connect(owner, &QObject::destroyed, this, [this, key]() {
                removePanel(key);
            });
            m_ownerConns.insert(key, conn);
        }
    }

    updateHeaderAndEmptyState();
    if(m_panelActive) {
        ensureCurrentPanel(false);
    }
}

void QWoSftpSidePanel::syncActiveSshPath(const QString &target, int gid, const QString &path)
{
    if(target.isEmpty() || path.isEmpty()) {
        return;
    }
    QPointer<QWoSftpWidget> panel = m_panels.value(panelKey(target, gid));
    if(panel) {
        panel->tryToSyncPath(path);
    }
}

void QWoSftpSidePanel::updateHeaderAndEmptyState()
{
    bool hasSession = !m_activeTarget.isEmpty();
    QString key = hasSession ? panelKey(m_activeTarget, m_activeGid) : QString();
    bool hasPanel = hasSession && m_panels.value(key) != nullptr;

    if(m_sessionLabel) {
        if(hasSession) {
            m_sessionLabel->setText(m_activeTarget);
            m_sessionLabel->setToolTip(m_activeTarget);
        }else{
            m_sessionLabel->setText(tr("No active SSH session"));
            m_sessionLabel->setToolTip(QString());
        }
    }
    if(m_btnPopout) {
        m_btnPopout->setEnabled(hasSession);
    }
    if(m_btnDisconnect) {
        m_btnDisconnect->setEnabled(hasPanel);
    }
    if(m_emptyLabel && m_btnEmptyAction) {
        if(hasSession) {
            const QString failReason = m_failedReasons.value(key);
            if(!failReason.isEmpty()) {
                m_emptyLabel->setText(
                    tr("SFTP is unavailable for %1.\n%2\n\n(Network devices such as Cisco/Huawei often allow SSH shell only.)")
                        .arg(m_activeTarget, failReason));
                m_btnEmptyAction->setText(tr("Retry SFTP"));
            }else{
                m_emptyLabel->setText(
                    tr("SFTP is not connected for %1.\nClick below to connect on demand.")
                        .arg(m_activeTarget));
                m_btnEmptyAction->setText(tr("Connect SFTP"));
            }
            m_btnEmptyAction->setVisible(true);
        }else{
            m_emptyLabel->setText(tr("Open or switch to an SSH tab to browse remote files via SFTP."));
            m_btnEmptyAction->setVisible(false);
        }
    }
}

void QWoSftpSidePanel::ensureCurrentPanel(bool forceCreate)
{
    if(m_stack == nullptr) {
        return;
    }
    if(m_activeTarget.isEmpty()) {
        m_stack->setCurrentWidget(m_emptyWidget);
        updateHeaderAndEmptyState();
        return;
    }

    QString key = panelKey(m_activeTarget, m_activeGid);
    if(forceCreate) {
        m_closedManually.remove(key);
        m_failedReasons.remove(key);
    }
    QPointer<QWoSftpWidget> panel = m_panels.value(key);
    if(panel == nullptr) {
        const bool allowAuto = QWoSetting::autoConnectSftpPanel()
                               && !m_closedManually.contains(key)
                               && !m_failedReasons.contains(key);
        if(!forceCreate && !allowAuto) {
            m_stack->setCurrentWidget(m_emptyWidget);
            updateHeaderAndEmptyState();
            return;
        }
        panel = new QWoSftpWidget(m_activeTarget, m_activeGid, true, m_stack);
        panel->setMinimumWidth(30);
        QObject::connect(panel, &QWoSftpWidget::sftpInitFailed, this, [this, key](const QString &reason) {
            m_failedReasons.insert(key, reason);
            QPointer<QWoSftpWidget> failedPanel = m_panels.take(key);
            if(failedPanel) {
                if(m_stack) {
                    m_stack->removeWidget(failedPanel);
                }
                failedPanel->deleteLater();
            }
            if(!m_activeTarget.isEmpty() && key == panelKey(m_activeTarget, m_activeGid)) {
                if(m_stack) {
                    m_stack->setCurrentWidget(m_emptyWidget);
                }
            }
            updateHeaderAndEmptyState();
        });
        m_panels.insert(key, panel);
        m_stack->addWidget(panel);
    }
    m_stack->setCurrentWidget(panel);
    updateHeaderAndEmptyState();
}

void QWoSftpSidePanel::removePanel(const QString &key)
{
    if(m_ownerConns.contains(key)) {
        QObject::disconnect(m_ownerConns.take(key));
    }
    m_owners.remove(key);
    m_closedManually.remove(key);
    m_failedReasons.remove(key);
    QPointer<QWoSftpWidget> panel = m_panels.take(key);
    if(panel) {
        if(m_stack) {
            m_stack->removeWidget(panel);
        }
        panel->deleteLater();
    }
    if(!m_activeTarget.isEmpty() && key == panelKey(m_activeTarget, m_activeGid)) {
        m_activeTarget.clear();
        m_activeGid = 0;
        if(m_stack) {
            m_stack->setCurrentWidget(m_emptyWidget);
        }
    }
    updateHeaderAndEmptyState();
}

void QWoSftpSidePanel::onPopoutClicked()
{
    if(!m_activeTarget.isEmpty()) {
        emit openSftpTabRequested(m_activeTarget, m_activeGid);
    }
}

void QWoSftpSidePanel::onDisconnectClicked()
{
    if(m_activeTarget.isEmpty()) {
        return;
    }
    QString key = panelKey(m_activeTarget, m_activeGid);
    m_closedManually.insert(key);
    QPointer<QWoSftpWidget> panel = m_panels.take(key);
    if(panel) {
        if(m_stack) {
            m_stack->removeWidget(panel);
        }
        panel->deleteLater();
    }
    if(m_stack) {
        m_stack->setCurrentWidget(m_emptyWidget);
    }
    updateHeaderAndEmptyState();
}

void QWoSftpSidePanel::onEmptyActionClicked()
{
    if(!m_activeTarget.isEmpty()) {
        ensureCurrentPanel(true);
    }
}
