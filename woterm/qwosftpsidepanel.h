/*******************************************************************************************
*
* Open-source SFTP side panel dock widget for FOSTerm (derived from WoTerm).
* Licensed under the Apache License, Version 2.0.
*
*******************************************************************************************/

#pragma once

#include <QWidget>
#include <QPointer>
#include <QMap>

class QLabel;
class QToolButton;
class QPushButton;
class QStackedWidget;
class QWoSftpWidget;

class QWoSftpSidePanel : public QWidget
{
    Q_OBJECT
public:
    explicit QWoSftpSidePanel(QWidget *parent = nullptr);
    ~QWoSftpSidePanel() override;

    void setPanelActive(bool active);
    void setActiveSshSession(const QString& target, int gid, QObject *owner = nullptr, bool sshConnected = true);
    void syncActiveSshPath(const QString& target, int gid, const QString& path);

signals:
    void openSftpTabRequested(const QString& target, int gid);

private slots:
    void onPopoutClicked();
    void onEmptyActionClicked();

private:
    static QString panelKey(const QString& target, int gid);
    void updateHeaderAndEmptyState();
    void ensureCurrentPanel(bool forceCreate = false);
    void removePanel(const QString& key);

private:
    QPointer<QLabel> m_sessionLabel;
    QPointer<QToolButton> m_btnPopout;
    QPointer<QStackedWidget> m_stack;
    QPointer<QWidget> m_emptyWidget;
    QPointer<QLabel> m_emptyLabel;
    QPointer<QPushButton> m_btnEmptyAction;

    QMap<QString, QPointer<QWoSftpWidget>> m_panels;
    QMap<QString, QPointer<QObject>> m_owners;
    QMap<QString, QMetaObject::Connection> m_ownerConns;
    QMap<QString, QString> m_failedReasons;

    QString m_activeTarget;
    int m_activeGid;
    bool m_activeSshConnected;
    bool m_panelActive;
};
