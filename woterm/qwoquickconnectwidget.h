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

#include "qwoglobal.h"

#include <QWidget>
#include <QPointer>
#include <QMap>
#include <QVariantMap>

class QLineEdit;
class QComboBox;
class QCheckBox;
class QPushButton;
class QToolButton;
class QLabel;
class QButtonGroup;
class QStackedWidget;

class QWoQuickConnectWidget : public QWidget
{
    Q_OBJECT
public:
    explicit QWoQuickConnectWidget(bool compactMode = false, QWidget *parent = nullptr);
    virtual ~QWoQuickConnectWidget();

    void setInitialInput(const QString& uri);
    void setProtocol(int openType);
    void setTargetGroup(const QString& group);
    void populateFromHistoryEntry(const QVariantMap& entry);
    void refreshGroups();
    void refreshHistory();
    void refreshSerialPorts();
    void refreshLocalShells(bool forceRefresh = false);
    void focusPrimaryInput();

    static bool resolveLocalShellShortcut(const QString& hint, QString& outCommand, QString& outTitle);

    static bool parseQuickUri(const QString& raw, HostInfo& outInfo, int& outOpenType);
    static int defaultPortForType(int openType);
    static QString protocolLabel(int openType);
    static QString protocolIconPath(int openType);
    static EHostType openTypeToHostType(int openType);
    static int hostTypeToOpenType(EHostType type);

signals:
    void readyToConnect(const QString& target, int type);
    void openLocalShellRequested();
    void openLocalShellWithCommandRequested(const QString& command, const QString& title);
    void openSerialPortRequested(const QString& portName = QString());
    void sessionSaved(const QString& name);
    void connectTriggered();
    void cancelRequested();

public slots:
    void onConnectClicked();
    void onResetClicked();

private slots:
    void onProtocolButtonClicked(int openType);
    void onQuickUriReturnPressed();
    void onParseUriClicked();
    void onHistoryActivated(int idx);
    void onClearHistoryClicked();
    void onAuthTypeChanged(int idx);
    void onTogglePasswordEcho();
    void onBrowseIdentity();
    void onBrowseProxyJump();
    void onSaveSessionToggled(bool checked);
    void onAddGroupClicked();
    void onRefreshSerialPorts();
    void onRefreshLocalShells();
    void onLocalShellChanged(int idx);

private:
    void buildUi();
    void updateProtocolUi(int openType);
    void applyParsedInfo(const HostInfo& hi, int openType);
    QString buildAutoSessionName(const HostInfo& hi) const;

private:
    bool m_compactMode;
    int m_currentOpenType;

    // Smart URI + history row
    QPointer<QLineEdit> m_editQuickUri;
    QPointer<QComboBox> m_comboHistory;
    QPointer<QToolButton> m_btnClearHistory;

    // Protocol selector
    QPointer<QButtonGroup> m_protoGroup;
    QMap<int, QPointer<QToolButton>> m_protoButtons;

    // Dynamic parameter stack: 0 = remote network, 1 = serial port, 2 = local shell, 3 = web
    QPointer<QStackedWidget> m_paramStack;

    // Network fields
    QPointer<QLineEdit> m_editHost;
    QPointer<QLineEdit> m_editPort;
    QPointer<QLineEdit> m_editUser;
    QPointer<QWidget> m_rowUser;
    QPointer<QComboBox> m_comboAuth;
    QPointer<QWidget> m_rowAuth;
    QPointer<QLineEdit> m_editPassword;
    QPointer<QToolButton> m_btnEye;
    QPointer<QWidget> m_rowPassword;
    QPointer<QLineEdit> m_editIdentity;
    QPointer<QToolButton> m_btnIdentityBrowse;
    QPointer<QWidget> m_rowIdentity;
    QPointer<QLineEdit> m_editProxyJump;
    QPointer<QToolButton> m_btnProxyBrowse;
    QPointer<QWidget> m_rowProxy;

    // Serial port fields
    QPointer<QComboBox> m_comboSerialPort;
    QPointer<QComboBox> m_comboBaudRate;
    QPointer<QComboBox> m_comboDataBits;
    QPointer<QComboBox> m_comboParity;
    QPointer<QComboBox> m_comboStopBits;
    QPointer<QComboBox> m_comboFlowControl;

    // Local shell / WSL fields
    QPointer<QComboBox> m_comboLocalShell;
    QPointer<QLineEdit> m_editLocalCommand;

    // Web browser fields
    QPointer<QLineEdit> m_editWebUrl;

    // Save session options
    QPointer<QWidget> m_saveSection;
    QPointer<QCheckBox> m_chkSaveSession;
    QPointer<QWidget> m_saveDetailsWidget;
    QPointer<QLineEdit> m_editSessionName;
    QPointer<QComboBox> m_comboGroup;
    QPointer<QToolButton> m_btnAddGroup;
    QPointer<QLineEdit> m_editMemo;

    // Action buttons
    QPointer<QPushButton> m_btnConnect;
    QPointer<QPushButton> m_btnReset;
    QPointer<QPushButton> m_btnCancel;
};
