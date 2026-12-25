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

#include "qwoquickconnectwidget.h"
#include "qwocredentialvault.h"
#ifdef FOSTERM_ENABLE_WEBVIEW2
#include "qwowebbrowserwidget.h"
#endif
#include "qwosshconf.h"
#include "qwosetting.h"
#include "qwohostlistmodel.h"
#include "qwohosttreemodel.h"
#include "qwoidentifydialog.h"
#include "qwohostsimplelist.h"
#include "qwogroupinputdialog.h"
#include "qkxmessagebox.h"
#include "qkxver.h"
#include "qwoutils.h"

#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGridLayout>
#include <QFormLayout>
#include <QLineEdit>
#include <QComboBox>
#include <QCheckBox>
#include <QPushButton>
#include <QToolButton>
#include <QLabel>
#include <QButtonGroup>
#include <QStackedWidget>
#include <QFrame>
#include <QIntValidator>
#include <QSerialPortInfo>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QScrollArea>
#include <QUrl>

QWoQuickConnectWidget::QWoQuickConnectWidget(bool compactMode, QWidget *parent)
    : QWidget(parent)
    , m_compactMode(compactMode)
    , m_currentOpenType(EOT_SSH)
{
    setObjectName("quickConnectWidget");
    buildUi();
    refreshGroups();
    refreshHistory();
    refreshSerialPorts();
    updateProtocolUi(EOT_SSH);

    QObject::connect(QWoSshConf::instance(), &QWoSshConf::dataReset, this, [=]() {
        refreshGroups();
    });
}

QWoQuickConnectWidget::~QWoQuickConnectWidget()
{
}

void QWoQuickConnectWidget::buildUi()
{
    QVBoxLayout *outerLayout = new QVBoxLayout(this);
    outerLayout->setContentsMargins(m_compactMode ? 8 : 14, m_compactMode ? 8 : 12,
                                    m_compactMode ? 8 : 14, m_compactMode ? 8 : 12);
    outerLayout->setSpacing(m_compactMode ? 8 : 10);

    // Header: Smart Quick URI input (like WindTerm quick bar)
    {
        QLabel *lblUri = new QLabel(tr("Quick URI / Address"), this);
        lblUri->setObjectName("quickSectionTitle");
        outerLayout->addWidget(lblUri);

        QHBoxLayout *uriRow = new QHBoxLayout();
        uriRow->setSpacing(4);
        m_editQuickUri = new QLineEdit(this);
        m_editQuickUri->setClearButtonEnabled(true);
        m_editQuickUri->setPlaceholderText(tr("e.g. ssh://root@192.168.1.10:22 or user@host:port"));
        QToolButton *btnParse = new QToolButton(this);
        btnParse->setObjectName("sessionToolBtn");
        btnParse->setIcon(QIcon("../private/skins/black/enter.png"));
        btnParse->setToolTip(tr("Parse URI and fill fields"));
        btnParse->setFixedSize(26, 24);
        uriRow->addWidget(m_editQuickUri, 1);
        uriRow->addWidget(btnParse);
        outerLayout->addLayout(uriRow);

        QObject::connect(m_editQuickUri, SIGNAL(returnPressed()), this, SLOT(onQuickUriReturnPressed()));
        QObject::connect(btnParse, SIGNAL(clicked()), this, SLOT(onParseUriClicked()));
    }

    // History row
    {
        QHBoxLayout *histRow = new QHBoxLayout();
        histRow->setSpacing(4);
        QLabel *lblHist = new QLabel(tr("History"), this);
        m_comboHistory = new QComboBox(this);
        m_comboHistory->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        m_btnClearHistory = new QToolButton(this);
        m_btnClearHistory->setObjectName("sessionToolBtn");
        m_btnClearHistory->setIcon(QIcon("../private/skins/black/removeall.png"));
        m_btnClearHistory->setToolTip(tr("Clear quick connect history"));
        m_btnClearHistory->setFixedSize(26, 24);
        histRow->addWidget(lblHist);
        histRow->addWidget(m_comboHistory, 1);
        histRow->addWidget(m_btnClearHistory);
        outerLayout->addLayout(histRow);

        QObject::connect(m_comboHistory, SIGNAL(activated(int)), this, SLOT(onHistoryActivated(int)));
        QObject::connect(m_btnClearHistory, SIGNAL(clicked()), this, SLOT(onClearHistoryClicked()));
    }

    // Protocol selector grid (WindTerm-style protocol tiles)
    {
        QLabel *lblProto = new QLabel(tr("Protocol"), this);
        lblProto->setObjectName("quickSectionTitle");
        outerLayout->addWidget(lblProto);

        QGridLayout *protoGrid = new QGridLayout();
        protoGrid->setSpacing(4);
        m_protoGroup = new QButtonGroup(this);
        m_protoGroup->setExclusive(true);

        struct ProtoDef {
            int openType;
            const char *name;
            const char *icon;
        };
        const ProtoDef defs[] = {
            { EOT_SSH,        "SSH",    "../private/skins/black/ssh2.png" },
            { EOT_SFTP,       "SFTP",   "../private/skins/black/sftp.png" },
            { EOT_TELNET,     "Telnet", "../private/skins/black/telnet.png" },
            { EOT_RLOGIN,     "RLogin", "../private/skins/black/rlogin.png" },
            { EOT_MSTSC,      "RDP",    "../private/skins/black/mstsc2.png" },
            { EOT_VNC,        "VNC",    "../private/skins/black/vnc2.png" },
            { EOT_SERIALPORT, "Serial", "../private/skins/black/serialport.png" },
            { EOT_PTY,        "Local",  "../private/skins/black/console.png" },
#ifdef FOSTERM_ENABLE_WEBVIEW2
            { EOT_WEB,        "Web",    "../private/skins/black/link.png" }
#endif
        };

        const int protoCount = static_cast<int>(sizeof(defs) / sizeof(defs[0]));
        const int cols = (protoCount == 9) ? 3 : 4;
        for(int i = 0; i < protoCount; ++i) {
            QToolButton *btn = new QToolButton(this);
            btn->setObjectName("quickProtoBtn");
            btn->setCheckable(true);
            btn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
            btn->setIcon(QIcon(defs[i].icon));
            btn->setIconSize(QSize(15, 15));
            btn->setText(defs[i].name);
            btn->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
            btn->setMinimumHeight(26);
            m_protoGroup->addButton(btn, defs[i].openType);
            m_protoButtons.insert(defs[i].openType, btn);
            protoGrid->addWidget(btn, i / cols, i % cols);
        }
        outerLayout->addLayout(protoGrid);

        QObject::connect(m_protoGroup, SIGNAL(buttonClicked(int)), this, SLOT(onProtocolButtonClicked(int)));
    }

    // Stacked parameters container
    m_paramStack = new QStackedWidget(this);
    outerLayout->addWidget(m_paramStack);

    // Page 0: Remote Network (SSH / SFTP / Telnet / RLogin / RDP / VNC)
    {
        QWidget *netPage = new QWidget(m_paramStack);
        QVBoxLayout *netLayout = new QVBoxLayout(netPage);
        netLayout->setContentsMargins(0, 2, 0, 2);
        netLayout->setSpacing(6);

        // Host + Port row
        QHBoxLayout *hpRow = new QHBoxLayout();
        hpRow->setSpacing(6);
        QLabel *lblHost = new QLabel(tr("Host:"), netPage);
        lblHost->setMinimumWidth(68);
        m_editHost = new QLineEdit(netPage);
        m_editHost->setPlaceholderText(tr("IP address or hostname"));
        QObject::connect(m_editHost, &QLineEdit::textEdited, this, [this](const QString &) {
            if(m_editPassword && !m_editPassword->text().isEmpty()) {
                m_editPassword->clear();
            }
        });
        QLabel *lblPort = new QLabel(tr("Port:"), netPage);
        m_editPort = new QLineEdit(netPage);
        m_editPort->setValidator(new QIntValidator(1, 65535, m_editPort));
        m_editPort->setFixedWidth(68);
        m_editPort->setText("22");
        hpRow->addWidget(lblHost);
        hpRow->addWidget(m_editHost, 1);
        hpRow->addWidget(lblPort);
        hpRow->addWidget(m_editPort);
        netLayout->addLayout(hpRow);

        // Auth type row (SSH / SFTP) - placed right after Host+Port with Account Combo picker beside it
        m_rowAuth = new QWidget(netPage);
        QHBoxLayout *authRow = new QHBoxLayout(m_rowAuth);
        authRow->setContentsMargins(0, 0, 0, 0);
        authRow->setSpacing(6);
        QLabel *lblAuth = new QLabel(tr("Auth:"), m_rowAuth);
        lblAuth->setMinimumWidth(68);
        m_comboAuth = new QComboBox(m_rowAuth);
        m_comboAuth->addItem(tr("Auto / Prompt"));
        m_comboAuth->addItem(tr("Password"));
        m_comboAuth->addItem(tr("Public Key"));
        m_comboAuth->setCurrentIndex(1);
        authRow->addWidget(lblAuth);
        authRow->addWidget(m_comboAuth, 1);
        netLayout->addWidget(m_rowAuth);
        QObject::connect(m_comboAuth, SIGNAL(currentIndexChanged(int)), this, SLOT(onAuthTypeChanged(int)));

        // Username row
        m_rowUser = new QWidget(netPage);
        QHBoxLayout *userRow = new QHBoxLayout(m_rowUser);
        userRow->setContentsMargins(0, 0, 0, 0);
        userRow->setSpacing(6);
        QLabel *lblUser = new QLabel(tr("Username:"), m_rowUser);
        lblUser->setMinimumWidth(68);
        m_editUser = new QLineEdit(m_rowUser);
        m_editUser->setPlaceholderText(tr("Login username (e.g. root)"));
        userRow->addWidget(lblUser);
        userRow->addWidget(m_editUser, 1);
        userRow->addWidget(QWoCredentialVault::createUsernamePickerButton(m_editUser, m_rowUser));
        netLayout->addWidget(m_rowUser);

        // Password row
        m_rowPassword = new QWidget(netPage);
        QHBoxLayout *pwdRow = new QHBoxLayout(m_rowPassword);
        pwdRow->setContentsMargins(0, 0, 0, 0);
        pwdRow->setSpacing(4);
        QLabel *lblPwd = new QLabel(tr("Password:"), m_rowPassword);
        lblPwd->setMinimumWidth(68);
        m_editPassword = new QLineEdit(m_rowPassword);
        m_editPassword->setEchoMode(QLineEdit::Password);
        m_editPassword->setPlaceholderText(tr("Optional (leave blank to prompt)"));
        m_btnEye = new QToolButton(m_rowPassword);
        m_btnEye->setObjectName("sessionToolBtn");
        m_btnEye->setIcon(QIcon("../private/skins/black/eye.png"));
        m_btnEye->setToolTip(tr("Show / Hide password"));
        m_btnEye->setFixedSize(26, 24);
        pwdRow->addWidget(lblPwd);
        pwdRow->addWidget(m_editPassword, 1);
        pwdRow->addWidget(QWoCredentialVault::createPasswordPickerButton(m_editPassword, m_rowPassword, false));
        pwdRow->addWidget(m_btnEye);
        netLayout->addWidget(m_rowPassword);
        QObject::connect(m_btnEye, SIGNAL(clicked()), this, SLOT(onTogglePasswordEcho()));

        // Attach Account Combo picker beside Auth dropdown now that m_editUser & m_editPassword exist
        authRow->addWidget(QWoCredentialVault::createComboPickerButton(m_editUser, m_editPassword, m_rowAuth, m_comboAuth));

        // Identity Key row
        m_rowIdentity = new QWidget(netPage);
        QHBoxLayout *idRow = new QHBoxLayout(m_rowIdentity);
        idRow->setContentsMargins(0, 0, 0, 0);
        idRow->setSpacing(4);
        QLabel *lblId = new QLabel(tr("Key File:"), m_rowIdentity);
        lblId->setMinimumWidth(68);
        m_editIdentity = new QLineEdit(m_rowIdentity);
        m_editIdentity->setReadOnly(true);
        m_editIdentity->setPlaceholderText(tr("Select identity key"));
        m_btnIdentityBrowse = new QToolButton(m_rowIdentity);
        m_btnIdentityBrowse->setObjectName("sessionToolBtn");
        m_btnIdentityBrowse->setIcon(QIcon("../private/skins/black/keyset.png"));
        m_btnIdentityBrowse->setToolTip(tr("Browse SSH identity keys"));
        m_btnIdentityBrowse->setFixedSize(26, 24);
        idRow->addWidget(lblId);
        idRow->addWidget(m_editIdentity, 1);
        idRow->addWidget(m_btnIdentityBrowse);
        netLayout->addWidget(m_rowIdentity);
        QObject::connect(m_btnIdentityBrowse, SIGNAL(clicked()), this, SLOT(onBrowseIdentity()));

        // ProxyJump row
        m_rowProxy = new QWidget(netPage);
        QHBoxLayout *proxyRow = new QHBoxLayout(m_rowProxy);
        proxyRow->setContentsMargins(0, 0, 0, 0);
        proxyRow->setSpacing(4);
        QLabel *lblProxy = new QLabel(tr("Jump Host:"), m_rowProxy);
        lblProxy->setMinimumWidth(68);
        m_editProxyJump = new QLineEdit(m_rowProxy);
        m_editProxyJump->setClearButtonEnabled(true);
        m_editProxyJump->setPlaceholderText(tr("Optional jump server(s)"));
        m_btnProxyBrowse = new QToolButton(m_rowProxy);
        m_btnProxyBrowse->setObjectName("sessionToolBtn");
        m_btnProxyBrowse->setIcon(QIcon("../private/skins/black/proxy.png"));
        m_btnProxyBrowse->setToolTip(tr("Choose jump host from saved sessions"));
        m_btnProxyBrowse->setFixedSize(26, 24);
        proxyRow->addWidget(lblProxy);
        proxyRow->addWidget(m_editProxyJump, 1);
        proxyRow->addWidget(m_btnProxyBrowse);
        netLayout->addWidget(m_rowProxy);
        QObject::connect(m_btnProxyBrowse, SIGNAL(clicked()), this, SLOT(onBrowseProxyJump()));

        netLayout->addStretch(1);
        m_paramStack->addWidget(netPage);

        QObject::connect(m_editHost, SIGNAL(returnPressed()), this, SLOT(onConnectClicked()));
        QObject::connect(m_editPort, SIGNAL(returnPressed()), this, SLOT(onConnectClicked()));
        QObject::connect(m_editUser, SIGNAL(returnPressed()), this, SLOT(onConnectClicked()));
        QObject::connect(m_editPassword, SIGNAL(returnPressed()), this, SLOT(onConnectClicked()));
    }

    // Page 1: Serial Port
    {
        QWidget *serialPage = new QWidget(m_paramStack);
        QFormLayout *serialForm = new QFormLayout(serialPage);
        serialForm->setContentsMargins(0, 2, 0, 2);
        serialForm->setSpacing(6);

        QHBoxLayout *portRow = new QHBoxLayout();
        portRow->setSpacing(4);
        m_comboSerialPort = new QComboBox(serialPage);
        m_comboSerialPort->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        QToolButton *btnRefPort = new QToolButton(serialPage);
        btnRefPort->setObjectName("sessionToolBtn");
        btnRefPort->setIcon(QIcon("../private/skins/black/reload.png"));
        btnRefPort->setToolTip(tr("Refresh serial ports"));
        btnRefPort->setFixedSize(26, 24);
        portRow->addWidget(m_comboSerialPort, 1);
        portRow->addWidget(btnRefPort);
        serialForm->addRow(tr("Port:"), portRow);
        QObject::connect(btnRefPort, SIGNAL(clicked()), this, SLOT(onRefreshSerialPorts()));

        m_comboBaudRate = new QComboBox(serialPage);
        m_comboBaudRate->addItems(QStringList() << "1200" << "2400" << "4800" << "9600"
                                                << "19200" << "38400" << "57600" << "115200");
        m_comboBaudRate->setCurrentText(QWoSetting::value("serialPort/baudRate", "115200").toString());
        serialForm->addRow(tr("Baud Rate:"), m_comboBaudRate);

        m_comboDataBits = new QComboBox(serialPage);
        m_comboDataBits->addItems(QStringList() << "5" << "6" << "7" << "8");
        m_comboDataBits->setCurrentText(QWoSetting::value("serialPort/dataBits", "8").toString());
        serialForm->addRow(tr("Data Bits:"), m_comboDataBits);

        m_comboParity = new QComboBox(serialPage);
        m_comboParity->addItems(QStringList() << "None" << "Even" << "Odd" << "Space" << "Mark");
        m_comboParity->setCurrentText(QWoSetting::value("serialPort/parity", "None").toString());
        serialForm->addRow(tr("Parity:"), m_comboParity);

        m_comboStopBits = new QComboBox(serialPage);
        m_comboStopBits->addItems(QStringList() << "1" << "1.5" << "2");
        m_comboStopBits->setCurrentText(QWoSetting::value("serialPort/stopBits", "1").toString());
        serialForm->addRow(tr("Stop Bits:"), m_comboStopBits);

        m_comboFlowControl = new QComboBox(serialPage);
        m_comboFlowControl->addItems(QStringList() << "None" << "RTS/CTS" << "XON/XOFF");
        m_comboFlowControl->setCurrentText(QWoSetting::value("serialPort/flowControl", "None").toString());
        serialForm->addRow(tr("Flow Control:"), m_comboFlowControl);

        m_paramStack->addWidget(serialPage);
    }

    // Page 2: Local Shell / WSL
    {
        QWidget *localPage = new QWidget(m_paramStack);
        QVBoxLayout *localLayout = new QVBoxLayout(localPage);
        localLayout->setContentsMargins(2, 6, 2, 6);
        localLayout->setSpacing(8);

        QFormLayout *localForm = new QFormLayout();
        localForm->setContentsMargins(0, 0, 0, 0);
        localForm->setSpacing(6);
        localForm->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);

        QHBoxLayout *shRow = new QHBoxLayout();
        shRow->setSpacing(4);
        m_comboLocalShell = new QComboBox(localPage);
        QToolButton *btnRefreshSh = new QToolButton(localPage);
        btnRefreshSh->setObjectName("sessionToolBtn");
        btnRefreshSh->setIcon(QIcon("../private/skins/black/reload.png"));
        btnRefreshSh->setToolTip(tr("Refresh local shells and WSL distributions"));
        btnRefreshSh->setFixedSize(26, 24);
        shRow->addWidget(m_comboLocalShell, 1);
        shRow->addWidget(btnRefreshSh);
        localForm->addRow(tr("Shell / WSL:"), shRow);

        m_editLocalCommand = new QLineEdit(localPage);
        m_editLocalCommand->setPlaceholderText(tr("Default local shell (leave empty) or custom command line"));
        localForm->addRow(tr("Command:"), m_editLocalCommand);

        localLayout->addLayout(localForm);

        QLabel *lblLocalDesc = new QLabel(
            tr("Choose PowerShell, CMD, Git Bash, or any installed WSL distribution. You can also customize the command line (e.g. add '-u root' for WSL)."), localPage);
        lblLocalDesc->setWordWrap(true);
        localLayout->addWidget(lblLocalDesc);
        localLayout->addStretch(1);

        QObject::connect(btnRefreshSh, SIGNAL(clicked()), this, SLOT(onRefreshLocalShells()));
        QObject::connect(m_comboLocalShell, SIGNAL(currentIndexChanged(int)), this, SLOT(onLocalShellChanged(int)));
        QObject::connect(m_editLocalCommand, SIGNAL(returnPressed()), this, SLOT(onConnectClicked()));

        m_paramStack->addWidget(localPage);
    }

    // Page 3: Web Browser URL
    {
        QWidget *webPage = new QWidget(m_paramStack);
        QVBoxLayout *webLayout = new QVBoxLayout(webPage);
        webLayout->setContentsMargins(0, 2, 0, 2);
        webLayout->setSpacing(6);

        QHBoxLayout *urlRow = new QHBoxLayout();
        urlRow->setSpacing(6);
        QLabel *lblUrl = new QLabel(tr("URL:"), webPage);
        lblUrl->setMinimumWidth(68);
        m_editWebUrl = new QLineEdit(webPage);
        m_editWebUrl->setClearButtonEnabled(true);
        m_editWebUrl->setPlaceholderText(tr("https://192.168.1.1:8443 or http://..."));
        urlRow->addWidget(lblUrl);
        urlRow->addWidget(m_editWebUrl, 1);
        webLayout->addLayout(urlRow);

        QLabel *lblWebDesc = new QLabel(
            tr("Open a web page inside a FOSTerm browser tab (supports intranet HTTP/HTTPS URLs)."), webPage);
        lblWebDesc->setWordWrap(true);
        webLayout->addWidget(lblWebDesc);
        webLayout->addStretch(1);

        QObject::connect(m_editWebUrl, SIGNAL(returnPressed()), this, SLOT(onConnectClicked()));
        m_paramStack->addWidget(webPage);
    }

    // Save Session option section (aligned with WindTerm's Quick Connect save option)
    {
        m_saveSection = new QWidget(this);
        QVBoxLayout *saveLayout = new QVBoxLayout(m_saveSection);
        saveLayout->setContentsMargins(0, 4, 0, 0);
        saveLayout->setSpacing(6);

        QFrame *sep = new QFrame(m_saveSection);
        sep->setFrameShape(QFrame::HLine);
        sep->setFrameShadow(QFrame::Sunken);
        saveLayout->addWidget(sep);

        m_chkSaveSession = new QCheckBox(tr("Save session to session manager"), m_saveSection);
        m_chkSaveSession->setChecked(QWoSetting::quickConnectSaveByDefault());
        saveLayout->addWidget(m_chkSaveSession);
        QObject::connect(m_chkSaveSession, SIGNAL(toggled(bool)), this, SLOT(onSaveSessionToggled(bool)));

        m_saveDetailsWidget = new QWidget(m_saveSection);
        QVBoxLayout *detLayout = new QVBoxLayout(m_saveDetailsWidget);
        detLayout->setContentsMargins(0, 0, 0, 0);
        detLayout->setSpacing(6);

        QHBoxLayout *nameRow = new QHBoxLayout();
        nameRow->setSpacing(6);
        QLabel *lblName = new QLabel(tr("Name:"), m_saveDetailsWidget);
        lblName->setMinimumWidth(68);
        m_editSessionName = new QLineEdit(m_saveDetailsWidget);
        m_editSessionName->setPlaceholderText(tr("Auto-generated if left empty"));
        nameRow->addWidget(lblName);
        nameRow->addWidget(m_editSessionName, 1);
        detLayout->addLayout(nameRow);

        QHBoxLayout *grpRow = new QHBoxLayout();
        grpRow->setSpacing(4);
        QLabel *lblGrp = new QLabel(tr("Group:"), m_saveDetailsWidget);
        lblGrp->setMinimumWidth(68);
        m_comboGroup = new QComboBox(m_saveDetailsWidget);
        m_comboGroup->setEditable(false);
        m_btnAddGroup = new QToolButton(m_saveDetailsWidget);
        m_btnAddGroup->setObjectName("sessionToolBtn");
        m_btnAddGroup->setIcon(QIcon("../private/skins/black/add.png"));
        m_btnAddGroup->setToolTip(tr("New group"));
        m_btnAddGroup->setFixedSize(26, 24);
        grpRow->addWidget(lblGrp);
        grpRow->addWidget(m_comboGroup, 1);
        grpRow->addWidget(m_btnAddGroup);
        detLayout->addLayout(grpRow);
        QObject::connect(m_btnAddGroup, SIGNAL(clicked()), this, SLOT(onAddGroupClicked()));

        QHBoxLayout *memoRow = new QHBoxLayout();
        memoRow->setSpacing(6);
        QLabel *lblMemo = new QLabel(tr("Memo:"), m_saveDetailsWidget);
        lblMemo->setMinimumWidth(68);
        m_editMemo = new QLineEdit(m_saveDetailsWidget);
        m_editMemo->setPlaceholderText(tr("Optional note / description"));
        memoRow->addWidget(lblMemo);
        memoRow->addWidget(m_editMemo, 1);
        detLayout->addLayout(memoRow);

        saveLayout->addWidget(m_saveDetailsWidget);
        m_saveDetailsWidget->setVisible(m_chkSaveSession->isChecked());
        outerLayout->addWidget(m_saveSection);
    }

    outerLayout->addStretch(1);

    // Bottom Action Bar
    {
        QHBoxLayout *btnRow = new QHBoxLayout();
        btnRow->setSpacing(6);

        m_btnReset = new QPushButton(tr("Reset"), this);
        m_btnReset->setIcon(QIcon("../private/skins/black/reload.png"));
        m_btnConnect = new QPushButton(tr("Connect"), this);
        m_btnConnect->setObjectName("btnQuickConnectPrimary");
        m_btnConnect->setIcon(QIcon("../private/skins/black/connect.png"));
        m_btnConnect->setDefault(true);

        btnRow->addWidget(m_btnReset);
        btnRow->addStretch(1);

        if(!m_compactMode) {
            m_btnCancel = new QPushButton(tr("Cancel"), this);
            btnRow->addWidget(m_btnCancel);
            QObject::connect(m_btnCancel, SIGNAL(clicked()), this, SIGNAL(cancelRequested()));
        }
        btnRow->addWidget(m_btnConnect);
        outerLayout->addLayout(btnRow);

        QObject::connect(m_btnReset, SIGNAL(clicked()), this, SLOT(onResetClicked()));
        QObject::connect(m_btnConnect, SIGNAL(clicked()), this, SLOT(onConnectClicked()));
    }
}

void QWoQuickConnectWidget::setInitialInput(const QString &uri)
{
    QString trimmed = uri.trimmed();
    m_editQuickUri->setText(trimmed);
    if(trimmed.isEmpty()) {
        return;
    }
    HostInfo hi;
    int openType = EOT_SSH;
    if(parseQuickUri(trimmed, hi, openType)) {
        applyParsedInfo(hi, openType);
    }
}

void QWoQuickConnectWidget::setProtocol(int openType)
{
    updateProtocolUi(openType);
}

void QWoQuickConnectWidget::setTargetGroup(const QString &group)
{
    if(group.isEmpty()) {
        return;
    }
    refreshGroups();
    int idx = m_comboGroup->findText(group);
    if(idx >= 0) {
        m_comboGroup->setCurrentIndex(idx);
    }
}

void QWoQuickConnectWidget::populateFromHistoryEntry(const QVariantMap &entry)
{
    if(entry.isEmpty()) {
        return;
    }
    int openType = entry.value("openType", EOT_SSH).toInt();
    updateProtocolUi(openType);
    if(openType == EOT_SERIALPORT) {
        QString sp = entry.value("serialPort").toString();
        if(!sp.isEmpty()) {
            int idx = m_comboSerialPort->findData(sp);
            if(idx < 0) {
                for(int i = 0; i < m_comboSerialPort->count(); ++i) {
                    if(m_comboSerialPort->itemData(i).toString().compare(sp, Qt::CaseInsensitive) == 0) {
                        idx = i;
                        break;
                    }
                }
            }
            if(idx >= 0) {
                m_comboSerialPort->setCurrentIndex(idx);
            }else{
                m_comboSerialPort->addItem(tr("%1 (Not detected)").arg(sp), sp);
                m_comboSerialPort->setCurrentIndex(m_comboSerialPort->count() - 1);
            }
        }
        if(entry.contains("baudRate")) {
            m_comboBaudRate->setCurrentText(entry.value("baudRate").toString());
        }
        return;
    }
    if(openType == EOT_PTY) {
        refreshLocalShells(false);
        QString cmd = entry.value("shellCommand").toString();
        if(!cmd.isEmpty() && m_comboLocalShell) {
            int matchIdx = -1;
            for(int i = 0; i < m_comboLocalShell->count(); ++i) {
                if(m_comboLocalShell->itemData(i, Qt::UserRole).toString() == cmd) {
                    matchIdx = i;
                    break;
                }
            }
            if(matchIdx >= 0) {
                m_comboLocalShell->setCurrentIndex(matchIdx);
            }else{
                m_comboLocalShell->setCurrentIndex(0);
            }
            if(m_editLocalCommand) {
                m_editLocalCommand->setText(cmd);
            }
        }
        return;
    }
    if(openType == EOT_WEB) {
        if(m_editWebUrl) {
            m_editWebUrl->setText(entry.value("host").toString());
        }
        return;
    }
    if(m_editPassword) {
        m_editPassword->clear();
    }
    m_editHost->setText(entry.value("host").toString());
    int port = entry.value("port", defaultPortForType(openType)).toInt();
    m_editPort->setText(QString::number(port));
    m_editUser->setText(entry.value("user").toString());
    QString idFile = entry.value("identityFile").toString();
    m_editIdentity->setText(idFile);
    m_editProxyJump->setText(entry.value("proxyJump").toString());
    int authIdx = entry.value("authType", idFile.isEmpty() ? 0 : 2).toInt();
    if(authIdx >= 0 && authIdx < m_comboAuth->count()) {
        m_comboAuth->setCurrentIndex(authIdx);
    }
    onAuthTypeChanged(m_comboAuth->currentIndex());
}

void QWoQuickConnectWidget::refreshGroups()
{
    QString current = m_comboGroup->currentText();
    QWoSshConf::instance()->refresh();
    QStringList names = QWoSshConf::instance()->groupNameList();
    if(!names.contains("Default")) {
        names.prepend("Default");
    }
    m_comboGroup->clear();
    m_comboGroup->addItems(names);
    if(!current.isEmpty() && names.contains(current)) {
        m_comboGroup->setCurrentText(current);
    }else{
        m_comboGroup->setCurrentText("Default");
    }
}

void QWoQuickConnectWidget::refreshHistory()
{
    m_comboHistory->blockSignals(true);
    m_comboHistory->clear();
    m_comboHistory->addItem(tr("-- Select recent quick connect --"), QVariant());

    QVariantList list = QWoSetting::quickConnectHistory();
    for(int i = 0; i < list.size(); ++i) {
        QVariantMap entry = list.at(i).toMap();
        int openType = entry.value("openType", EOT_SSH).toInt();
        QString label = entry.value("display").toString();
        if(label.isEmpty()) {
            QString proto = protocolLabel(openType);
            QString user = entry.value("user").toString();
            QString host = entry.value("host").toString();
            int port = entry.value("port", defaultPortForType(openType)).toInt();
            if(openType == EOT_SERIALPORT) {
                label = QString("[%1] %2").arg(proto, entry.value("serialPort").toString());
            }else if(openType == EOT_PTY) {
                label = QString("[%1] Local Shell").arg(proto);
            }else if(openType == EOT_WEB) {
                label = QString("[%1] %2").arg(proto, host);
            }else if(!user.isEmpty()) {
                label = QString("[%1] %2@%3:%4").arg(proto, user, host).arg(port);
            }else{
                label = QString("[%1] %2:%3").arg(proto, host).arg(port);
            }
        }
        m_comboHistory->addItem(QIcon(protocolIconPath(openType)), label, entry);
    }
    m_comboHistory->setCurrentIndex(0);
    m_comboHistory->blockSignals(false);
}

void QWoQuickConnectWidget::refreshSerialPorts()
{
    QString current = m_comboSerialPort->currentText();
    m_comboSerialPort->clear();
    QList<QSerialPortInfo> infos = QSerialPortInfo::availablePorts();
    for(int i = 0; i < infos.size(); ++i) {
        const QSerialPortInfo &info = infos.at(i);
        QString label = info.portName();
        if(!info.description().isEmpty()) {
            m_comboSerialPort->addItem(QString("%1 (%2)").arg(label, info.description()), label);
        }else{
            m_comboSerialPort->addItem(label, label);
        }
    }
    if(m_comboSerialPort->count() == 0) {
        m_comboSerialPort->addItem(tr("No serial port detected"), QString());
    }else if(!current.isEmpty()) {
        int idx = m_comboSerialPort->findText(current);
        if(idx >= 0) {
            m_comboSerialPort->setCurrentIndex(idx);
        }
    }
}

void QWoQuickConnectWidget::refreshLocalShells(bool forceRefresh)
{
    if(!m_comboLocalShell) {
        return;
    }
    QString prevCmd = m_comboLocalShell->currentData(Qt::UserRole).toString();
    m_comboLocalShell->blockSignals(true);
    m_comboLocalShell->clear();
    m_comboLocalShell->addItem(tr("Default Local Shell"), QString());
    m_comboLocalShell->setItemData(0, tr("Local Shell"), Qt::UserRole + 1);

    QList<QWoUtils::LocalShellProfile> shells = QWoUtils::availableLocalShells(forceRefresh);
    for(const QWoUtils::LocalShellProfile &p : shells) {
        int idx = m_comboLocalShell->count();
        m_comboLocalShell->addItem(QIcon("../private/skins/black/console.png"), p.name, p.command);
        m_comboLocalShell->setItemData(idx, p.name, Qt::UserRole + 1);
        m_comboLocalShell->setItemData(idx, p.id, Qt::UserRole + 2);
    }

    int targetIdx = 0;
    if(!prevCmd.isEmpty()) {
        for(int i = 0; i < m_comboLocalShell->count(); ++i) {
            if(m_comboLocalShell->itemData(i, Qt::UserRole).toString() == prevCmd) {
                targetIdx = i;
                break;
            }
        }
    }
    m_comboLocalShell->setCurrentIndex(targetIdx);
    m_comboLocalShell->blockSignals(false);
    onLocalShellChanged(targetIdx);
}

bool QWoQuickConnectWidget::resolveLocalShellShortcut(const QString &hint, QString &outCommand, QString &outTitle)
{
    outCommand.clear();
    outTitle.clear();
    QString h = hint.trimmed();
    if(h.isEmpty()) {
        return false;
    }
    QString lower = h.toLower();
    QList<QWoUtils::LocalShellProfile> shells = QWoUtils::availableLocalShells(false);
    for(const QWoUtils::LocalShellProfile &p : shells) {
        if(p.id.compare(h, Qt::CaseInsensitive) == 0 || p.name.compare(h, Qt::CaseInsensitive) == 0) {
            outCommand = p.command;
            outTitle = p.name;
            return true;
        }
    }
    if(lower == "wsl") {
        for(const QWoUtils::LocalShellProfile &p : shells) {
            if(p.category == "wsl") {
                outCommand = p.command;
                outTitle = p.name;
                return true;
            }
        }
        QString wslExe = QWoUtils::extractExecutableFromCommand("wsl.exe");
        if(!wslExe.isEmpty()) {
            outCommand = wslExe;
            outTitle = "WSL";
            return true;
        }
        return false;
    }
    if(lower.startsWith("wsl:")) {
        QString distro = h.mid(4).trimmed();
        for(const QWoUtils::LocalShellProfile &p : shells) {
            if(p.category == "wsl" && p.id.mid(4).compare(distro, Qt::CaseInsensitive) == 0) {
                outCommand = p.command;
                outTitle = p.name;
                return true;
            }
        }
        QString wslExe = QWoUtils::extractExecutableFromCommand("wsl.exe");
        if(!wslExe.isEmpty() && !distro.isEmpty()) {
            outCommand = QString("\"%1\" -d \"%2\"").arg(wslExe, distro);
            outTitle = QString("WSL: %1").arg(distro);
            return true;
        }
    }
    return false;
}

void QWoQuickConnectWidget::focusPrimaryInput()
{
    if(m_currentOpenType == EOT_PTY || m_currentOpenType == EOT_SERIALPORT) {
        m_btnConnect->setFocus();
    }else if(m_currentOpenType == EOT_WEB) {
        if(m_editWebUrl && m_editWebUrl->text().trimmed().isEmpty()) {
            m_editWebUrl->setFocus();
        }else{
            m_btnConnect->setFocus();
        }
    }else if(m_editHost->text().isEmpty()) {
        m_editHost->setFocus();
    }else if(m_rowUser->isVisible() && m_editUser->text().isEmpty()) {
        m_editUser->setFocus();
    }else if(m_rowPassword->isVisible() && m_editPassword->text().isEmpty()) {
        m_editPassword->setFocus();
    }else{
        m_btnConnect->setFocus();
    }
}

bool QWoQuickConnectWidget::parseQuickUri(const QString &raw, HostInfo &outInfo, int &outOpenType)
{
    QString text = raw.trimmed();
    if(text.isEmpty()) {
        return false;
    }

    outInfo = HostInfo();
    outInfo.type = SshWithSftp;
    outOpenType = EOT_SSH;
    bool explicitScheme = false;

    // Special shortcuts
    QString lower = text.toLower();
    if(lower == "local" || lower == "local://" || lower == "shell") {
        outOpenType = EOT_PTY;
        return true;
    }
    if(lower == "cmd" || lower == "powershell" || lower == "pwsh" || lower == "gitbash" || lower == "bash" || lower == "wsl" || lower == "wsl://") {
        outOpenType = EOT_PTY;
        outInfo.host = (lower == "bash") ? QString("gitbash") : (lower == "wsl://" ? QString("wsl") : lower);
        return true;
    }
    if(lower.startsWith("wsl://")) {
        outOpenType = EOT_PTY;
        QString distro = text.mid(6).trimmed();
        while(distro.endsWith(QLatin1Char('/'))) {
            distro.chop(1);
        }
        outInfo.host = distro.isEmpty() ? QStringLiteral("wsl") : QString("wsl:%1").arg(distro);
        return true;
    }
    if(lower.startsWith("wsl:")) {
        outOpenType = EOT_PTY;
        QString distro = text.mid(4).trimmed();
        while(distro.endsWith(QLatin1Char('/'))) {
            distro.chop(1);
        }
        outInfo.host = distro.isEmpty() ? QStringLiteral("wsl") : QString("wsl:%1").arg(distro);
        return true;
    }
    if(lower.startsWith("serial://")) {
        outOpenType = EOT_SERIALPORT;
        outInfo.type = SerialPort;
        outInfo.host = text.mid(9).trimmed();
        return true;
    }
    if(lower.startsWith("com") && lower.length() <= 6) {
        bool ok = false;
        lower.mid(3).toInt(&ok);
        if(ok) {
            outOpenType = EOT_SERIALPORT;
            outInfo.type = SerialPort;
            outInfo.host = text.toUpper();
            return true;
        }
    }

    if(lower.startsWith("http://") || lower.startsWith("https://")) {
        QUrl webUrl(text, QUrl::TolerantMode);
        if(!webUrl.isValid() || webUrl.host().trimmed().isEmpty()) {
            return false;
        }
        outOpenType = EOT_WEB;
        outInfo.type = WebBrowser;
        outInfo.host = text;
        outInfo.port = lower.startsWith("http://") ? 80 : 443;
        return true;
    }

    // Parse protocol scheme: proto://...
    int schemePos = text.indexOf("://");
    if(schemePos > 0) {
        QString scheme = text.left(schemePos).toLower();
        text = text.mid(schemePos + 3);
        explicitScheme = true;
        if(scheme == "ssh") {
            outOpenType = EOT_SSH;
            outInfo.type = SshWithSftp;
        }else if(scheme == "sftp" || scheme == "ftp") {
            outOpenType = EOT_SFTP;
            outInfo.type = SftpOnly;
        }else if(scheme == "telnet") {
            outOpenType = EOT_TELNET;
            outInfo.type = Telnet;
        }else if(scheme == "rlogin") {
            outOpenType = EOT_RLOGIN;
            outInfo.type = RLogin;
        }else if(scheme == "rdp" || scheme == "mstsc") {
            outOpenType = EOT_MSTSC;
            outInfo.type = Mstsc;
        }else if(scheme == "vnc") {
            outOpenType = EOT_VNC;
            outInfo.type = Vnc;
        }else{
            return false;
        }
    }

    // Parse user[:password]@host[:port] first so passwords containing '/' are preserved.
    int atPos = text.lastIndexOf('@');
    if(atPos >= 0) {
        QString authPart = text.left(atPos);
        text = text.mid(atPos + 1);
        int colonPos = authPart.indexOf(':');
        if(colonPos >= 0) {
            outInfo.user = authPart.left(colonPos);
            outInfo.password = authPart.mid(colonPos + 1);
        }else{
            outInfo.user = authPart;
        }
    }

    // Strip trailing path from host[:port]/path if present
    int slashPos = text.indexOf('/');
    if(slashPos >= 0) {
        text = text.left(slashPos);
    }

    // Parse host and optional port (supporting [ipv6]:port)
    QString hostPart = text;
    int port = 0;
    if(text.startsWith('[')) {
        int closeBracket = text.indexOf(']');
        if(closeBracket < 0) {
            return false;
        }
        hostPart = text.mid(1, closeBracket - 1);
        if(closeBracket + 1 < text.length()) {
            if(text.at(closeBracket + 1) != ':') {
                return false;
            }
            bool ok = false;
            int parsedPort = text.mid(closeBracket + 2).toInt(&ok);
            if(!ok || parsedPort < 1 || parsedPort > 65535) {
                return false;
            }
            port = parsedPort;
        }
    }else if(text.count(':') > 1){
        // Bare IPv6 address without brackets (e.g. ::1 or fe80::1)
        hostPart = text;
    }else{
        int colonPos = text.lastIndexOf(':');
        if(colonPos > 0) {
            bool ok = false;
            int parsedPort = text.mid(colonPos + 1).toInt(&ok);
            if(ok && parsedPort >= 1 && parsedPort <= 65535) {
                hostPart = text.left(colonPos);
                port = parsedPort;
            }else{
                return false;
            }
        }
    }

    hostPart = hostPart.trimmed();
    if(hostPart.isEmpty() || hostPart.contains(' ')) {
        return false;
    }

    // Infer protocol from well-known port if scheme was omitted
    if(!explicitScheme && port > 0) {
        if(port == 22) {
            outOpenType = EOT_SSH;
            outInfo.type = SshWithSftp;
        }else if(port == 23) {
            outOpenType = EOT_TELNET;
            outInfo.type = Telnet;
        }else if(port == 513) {
            outOpenType = EOT_RLOGIN;
            outInfo.type = RLogin;
        }else if(port == 3389) {
            outOpenType = EOT_MSTSC;
            outInfo.type = Mstsc;
        }else if(port >= 5900 && port <= 5999) {
            outOpenType = EOT_VNC;
            outInfo.type = Vnc;
        }
    }

    outInfo.host = hostPart;
    outInfo.port = (port > 0) ? port : defaultPortForType(outOpenType);
    return true;
}

int QWoQuickConnectWidget::defaultPortForType(int openType)
{
    switch(openType) {
    case EOT_SSH:
    case EOT_SFTP:
        return 22;
    case EOT_TELNET:
        return 23;
    case EOT_RLOGIN:
        return 513;
    case EOT_MSTSC:
        return 3389;
    case EOT_VNC:
        return 5901;
    case EOT_WEB:
        return 443;
    default:
        return 22;
    }
}

QString QWoQuickConnectWidget::protocolLabel(int openType)
{
    switch(openType) {
    case EOT_SSH:        return "SSH";
    case EOT_SFTP:       return "SFTP";
    case EOT_TELNET:     return "Telnet";
    case EOT_RLOGIN:     return "RLogin";
    case EOT_MSTSC:      return "RDP";
    case EOT_VNC:        return "VNC";
    case EOT_WEB:        return "Web";
    case EOT_SERIALPORT: return "Serial";
    case EOT_PTY:        return "Local";
    default:             return "SSH";
    }
}

QString QWoQuickConnectWidget::protocolIconPath(int openType)
{
    switch(openType) {
    case EOT_SSH:        return "../private/skins/black/ssh2.png";
    case EOT_SFTP:       return "../private/skins/black/sftp.png";
    case EOT_TELNET:     return "../private/skins/black/telnet.png";
    case EOT_RLOGIN:     return "../private/skins/black/rlogin.png";
    case EOT_MSTSC:      return "../private/skins/black/mstsc2.png";
    case EOT_VNC:        return "../private/skins/black/vnc2.png";
    case EOT_WEB:        return "../private/skins/black/link.png";
    case EOT_SERIALPORT: return "../private/skins/black/serialport.png";
    case EOT_PTY:        return "../private/skins/black/console.png";
    default:             return "../private/skins/black/ssh2.png";
    }
}

EHostType QWoQuickConnectWidget::openTypeToHostType(int openType)
{
    switch(openType) {
    case EOT_SSH:        return SshWithSftp;
    case EOT_SFTP:       return SftpOnly;
    case EOT_TELNET:     return Telnet;
    case EOT_RLOGIN:     return RLogin;
    case EOT_MSTSC:      return Mstsc;
    case EOT_VNC:        return Vnc;
    case EOT_WEB:        return WebBrowser;
    case EOT_SERIALPORT: return SerialPort;
    default:             return SshWithSftp;
    }
}

int QWoQuickConnectWidget::hostTypeToOpenType(EHostType type)
{
    switch(type) {
    case SshWithSftp: return EOT_SSH;
    case SftpOnly:    return EOT_SFTP;
    case Telnet:      return EOT_TELNET;
    case RLogin:      return EOT_RLOGIN;
    case Mstsc:       return EOT_MSTSC;
    case Vnc:         return EOT_VNC;
    case WebBrowser:  return EOT_WEB;
    case SerialPort:  return EOT_SERIALPORT;
    default:          return EOT_SSH;
    }
}

void QWoQuickConnectWidget::updateProtocolUi(int openType)
{
    int oldDefault = defaultPortForType(m_currentOpenType);
    if(openType != m_currentOpenType && m_editPassword) {
        m_editPassword->clear();
    }
    m_currentOpenType = openType;

    if(m_protoButtons.contains(openType) && m_protoButtons.value(openType)) {
        m_protoButtons.value(openType)->setChecked(true);
    }

    if(openType == EOT_SERIALPORT) {
        m_paramStack->setCurrentIndex(1);
        m_saveSection->setVisible(false);
        refreshSerialPorts();
        return;
    }
    if(openType == EOT_PTY) {
        m_paramStack->setCurrentIndex(2);
        m_saveSection->setVisible(false);
        if(m_comboLocalShell && m_comboLocalShell->count() == 0) {
            refreshLocalShells(false);
        }
        return;
    }
    if(openType == EOT_WEB) {
        m_paramStack->setCurrentIndex(3);
        m_saveSection->setVisible(true);
        return;
    }

    m_paramStack->setCurrentIndex(0);
    m_saveSection->setVisible(true);

    // Update default port only if empty or currently matching previous protocol's default
    QString curPort = m_editPort->text().trimmed();
    if(curPort.isEmpty() || curPort.toInt() == oldDefault) {
        m_editPort->setText(QString::number(defaultPortForType(openType)));
    }

    bool isSshFamily = (openType == EOT_SSH || openType == EOT_SFTP);
    bool isVnc = (openType == EOT_VNC);

    m_rowUser->setVisible(!isVnc);
    m_rowAuth->setVisible(isSshFamily);
    m_rowProxy->setVisible(isSshFamily);

    if(isSshFamily) {
        onAuthTypeChanged(m_comboAuth->currentIndex());
    }else{
        m_rowPassword->setVisible(true);
        m_rowIdentity->setVisible(false);
    }
}

void QWoQuickConnectWidget::applyParsedInfo(const HostInfo &hi, int openType)
{
    updateProtocolUi(openType);
    if(openType == EOT_SERIALPORT) {
        if(!hi.host.isEmpty()) {
            bool found = false;
            for(int i = 0; i < m_comboSerialPort->count(); ++i) {
                if(m_comboSerialPort->itemData(i).toString().compare(hi.host, Qt::CaseInsensitive) == 0) {
                    m_comboSerialPort->setCurrentIndex(i);
                    found = true;
                    break;
                }
            }
            if(!found) {
                m_comboSerialPort->addItem(hi.host, hi.host);
                m_comboSerialPort->setCurrentIndex(m_comboSerialPort->count() - 1);
            }
        }
        return;
    }
    if(openType == EOT_PTY) {
        refreshLocalShells(false);
        if(!hi.host.isEmpty() && m_comboLocalShell) {
            QString cmd, title;
            if(resolveLocalShellShortcut(hi.host, cmd, title)) {
                bool matched = false;
                for(int i = 0; i < m_comboLocalShell->count(); ++i) {
                    if(m_comboLocalShell->itemData(i, Qt::UserRole).toString() == cmd) {
                        m_comboLocalShell->setCurrentIndex(i);
                        matched = true;
                        break;
                    }
                }
                if(!matched && m_editLocalCommand) {
                    m_editLocalCommand->setText(cmd);
                }
            }
        }
        return;
    }
    if(openType == EOT_WEB) {
        if(m_editWebUrl) {
            m_editWebUrl->setText(hi.host);
        }
        return;
    }
    if(m_editPassword) {
        m_editPassword->clear();
    }
    m_editHost->setText(hi.host);
    if(hi.port > 0) {
        m_editPort->setText(QString::number(hi.port));
    }
    if(!hi.user.isEmpty()) {
        m_editUser->setText(hi.user);
    }
    if(!hi.password.isEmpty()) {
        m_editPassword->setText(hi.password);
        if(openType == EOT_SSH || openType == EOT_SFTP) {
            m_comboAuth->setCurrentIndex(1);
            onAuthTypeChanged(1);
        }
    }else if(openType == EOT_SSH || openType == EOT_SFTP) {
        m_comboAuth->setCurrentIndex(0);
        onAuthTypeChanged(0);
    }
}

QString QWoQuickConnectWidget::buildAutoSessionName(const HostInfo &hi) const
{
    if(m_currentOpenType == EOT_WEB) {
        QUrl parsed(hi.host, QUrl::TolerantMode);
        QString base = parsed.host().trimmed();
        if(!base.isEmpty() && parsed.port() > 0 && parsed.port() != 80 && parsed.port() != 443) {
            base.append(QString(":%1").arg(parsed.port()));
        }
        if(base.isEmpty()) {
            base = hi.host.trimmed().left(32);
        }
        base.replace(';', '_');
        return base;
    }
    QString base;
    if(!hi.user.isEmpty()) {
        base = QString("%1@%2").arg(hi.user, hi.host);
    }else{
        base = hi.host;
    }
    int defPort = defaultPortForType(m_currentOpenType);
    if(hi.port > 0 && hi.port != defPort) {
        base.append(QString(":%1").arg(hi.port));
    }
    base.replace(';', '_');
    return base;
}

void QWoQuickConnectWidget::onProtocolButtonClicked(int openType)
{
    updateProtocolUi(openType);
}

void QWoQuickConnectWidget::onQuickUriReturnPressed()
{
    QString raw = m_editQuickUri->text().trimmed();
    if(raw.isEmpty()) {
        return;
    }
    HostInfo hi;
    int openType = EOT_SSH;
    if(!parseQuickUri(raw, hi, openType)) {
        QKxMessageBox::warning(this, tr("Quick Connect"), tr("Invalid quick connect address: %1").arg(raw));
        m_editQuickUri->setFocus();
        m_editQuickUri->selectAll();
        return;
    }
    applyParsedInfo(hi, openType);
    if(m_currentOpenType == EOT_PTY || m_currentOpenType == EOT_SERIALPORT) {
        onConnectClicked();
        return;
    }
    if(m_currentOpenType == EOT_WEB) {
        if(m_editWebUrl && !m_editWebUrl->text().trimmed().isEmpty()) {
            onConnectClicked();
        }else{
            focusPrimaryInput();
        }
        return;
    }
    // If host (and user when required) are present, connect immediately like WindTerm
    bool needUser = (m_currentOpenType == EOT_SSH || m_currentOpenType == EOT_SFTP);
    if(!m_editHost->text().trimmed().isEmpty() && (!needUser || !m_editUser->text().trimmed().isEmpty())) {
        onConnectClicked();
    }else{
        focusPrimaryInput();
    }
}

void QWoQuickConnectWidget::onParseUriClicked()
{
    QString raw = m_editQuickUri->text().trimmed();
    if(raw.isEmpty()) {
        return;
    }
    HostInfo hi;
    int openType = EOT_SSH;
    if(parseQuickUri(raw, hi, openType)) {
        applyParsedInfo(hi, openType);
    }
}

void QWoQuickConnectWidget::onHistoryActivated(int idx)
{
    if(idx <= 0) {
        return;
    }
    QVariantMap entry = m_comboHistory->itemData(idx).toMap();
    populateFromHistoryEntry(entry);
    focusPrimaryInput();
}

void QWoQuickConnectWidget::onClearHistoryClicked()
{
    QWoSetting::clearQuickConnectHistory();
    refreshHistory();
}

void QWoQuickConnectWidget::onAuthTypeChanged(int idx)
{
    if(m_currentOpenType != EOT_SSH && m_currentOpenType != EOT_SFTP) {
        return;
    }
    if(idx == 0) {
        // Auto / prompt
        m_rowPassword->setVisible(false);
        m_rowIdentity->setVisible(false);
    }else if(idx == 1) {
        // Password
        m_rowPassword->setVisible(true);
        m_rowIdentity->setVisible(false);
    }else{
        // Public key
        m_rowPassword->setVisible(false);
        m_rowIdentity->setVisible(true);
    }
}

void QWoQuickConnectWidget::onTogglePasswordEcho()
{
    if(m_editPassword->echoMode() == QLineEdit::Password) {
        m_editPassword->setEchoMode(QLineEdit::Normal);
    }else{
        m_editPassword->setEchoMode(QLineEdit::Password);
    }
}

void QWoQuickConnectWidget::onBrowseIdentity()
{
    QString keyName = QWoIdentifyDialog::open(false, this);
    if(keyName.isEmpty()) {
        return;
    }
    m_editIdentity->setText(QDir::toNativeSeparators(keyName));
}

void QWoQuickConnectWidget::onBrowseProxyJump()
{
    QWoHostSimpleList dlg(SshBase, this);
    dlg.exec();
    HostInfo hi;
    if(!dlg.result(&hi)) {
        return;
    }
    QString jumpers = m_editProxyJump->text().trimmed();
    if(jumpers.isEmpty()) {
        m_editProxyJump->setText(hi.name);
    }else{
        jumpers.append(";");
        jumpers.append(hi.name);
        m_editProxyJump->setText(jumpers);
    }
}

void QWoQuickConnectWidget::onSaveSessionToggled(bool checked)
{
    m_saveDetailsWidget->setVisible(checked);
    QWoSetting::setQuickConnectSaveByDefault(checked);
}

void QWoQuickConnectWidget::onAddGroupClicked()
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
        refreshGroups();
        m_comboGroup->setCurrentText(name);
        if(dlgPtr) {
            dlgPtr->accept();
        }
    });
    dlg.exec();
}

void QWoQuickConnectWidget::onRefreshSerialPorts()
{
    refreshSerialPorts();
}

void QWoQuickConnectWidget::onRefreshLocalShells()
{
    refreshLocalShells(true);
}

void QWoQuickConnectWidget::onLocalShellChanged(int idx)
{
    if(!m_comboLocalShell || !m_editLocalCommand || idx < 0) {
        return;
    }
    QString cmd = m_comboLocalShell->itemData(idx, Qt::UserRole).toString();
    m_editLocalCommand->setText(cmd);
}

void QWoQuickConnectWidget::onResetClicked()
{
    m_editQuickUri->clear();
    m_editHost->clear();
    if(m_editWebUrl) {
        m_editWebUrl->clear();
    }
    m_editPort->setText(QString::number(defaultPortForType(m_currentOpenType)));
    m_editUser->clear();
    m_editPassword->clear();
    m_editIdentity->clear();
    m_editProxyJump->clear();
    m_editSessionName->clear();
    m_editMemo->clear();
    m_comboAuth->setCurrentIndex(0);
    onAuthTypeChanged(0);
    focusPrimaryInput();
}

void QWoQuickConnectWidget::onConnectClicked()
{
    // If user typed directly into Quick URI box without pressing Enter while the active form is empty,
    // parse it first so protocol-switching URIs (https://, wsl://, serial://, etc.) work cleanly.
    const QString pendingUri = m_editQuickUri ? m_editQuickUri->text().trimmed() : QString();
    const bool isNetworkForm = (m_currentOpenType != EOT_PTY && m_currentOpenType != EOT_SERIALPORT && m_currentOpenType != EOT_WEB);
    if(!pendingUri.isEmpty() && isNetworkForm && m_editHost->text().trimmed().isEmpty()) {
        HostInfo parsedHi;
        int parsedType = EOT_SSH;
        if(parseQuickUri(pendingUri, parsedHi, parsedType)) {
            applyParsedInfo(parsedHi, parsedType);
        }
    }

    // Local shell / WSL
    if(m_currentOpenType == EOT_PTY) {
        QString cmd = m_editLocalCommand ? m_editLocalCommand->text().trimmed() : QString();
        QString title;
        if(m_comboLocalShell && m_comboLocalShell->currentIndex() > 0) {
            title = m_comboLocalShell->currentData(Qt::UserRole + 1).toString();
        }
        if(title.isEmpty()) {
            title = cmd.isEmpty() ? tr("Local Shell") : QFileInfo(QWoUtils::extractExecutableFromCommand(cmd)).baseName();
        }
        QVariantMap entry;
        entry.insert("openType", EOT_PTY);
        entry.insert("protocol", protocolLabel(EOT_PTY));
        entry.insert("shellCommand", cmd);
        entry.insert("shellTitle", title);
        entry.insert("display", cmd.isEmpty() ? tr("[Local] Local Shell") : QString("[Local] %1").arg(title));
        QWoSetting::addQuickConnectHistory(entry);
        refreshHistory();
        if(cmd.isEmpty()) {
            emit openLocalShellRequested();
        }else{
            emit openLocalShellWithCommandRequested(cmd, title);
        }
        emit connectTriggered();
        return;
    }

    // Serial port
    if(m_currentOpenType == EOT_SERIALPORT) {
        QString portName = m_comboSerialPort->currentData().toString();
        if(!portName.isEmpty()) {
            QWoSetting::setValue("serialPort/portName", portName);
        }
        QWoSetting::setValue("serialPort/baudRate", m_comboBaudRate->currentText());
        QWoSetting::setValue("serialPort/dataBits", m_comboDataBits->currentText());
        QWoSetting::setValue("serialPort/parity", m_comboParity->currentText());
        QWoSetting::setValue("serialPort/stopBits", m_comboStopBits->currentText());
        QWoSetting::setValue("serialPort/flowControl", m_comboFlowControl->currentText());

        QVariantMap entry;
        entry.insert("openType", EOT_SERIALPORT);
        entry.insert("protocol", protocolLabel(EOT_SERIALPORT));
        entry.insert("serialPort", portName);
        entry.insert("baudRate", m_comboBaudRate->currentText());
        entry.insert("display", QString("[Serial] %1 (%2)")
                                    .arg(portName.isEmpty() ? tr("SerialPort") : portName,
                                         m_comboBaudRate->currentText()));
        QWoSetting::addQuickConnectHistory(entry);
        refreshHistory();
        emit openSerialPortRequested(portName);
        emit connectTriggered();
        return;
    }

    // Web browser tab
    if(m_currentOpenType == EOT_WEB) {
        QString rawUrl = m_editWebUrl ? m_editWebUrl->text().trimmed() : QString();
        if(rawUrl.isEmpty() && !m_editQuickUri->text().trimmed().isEmpty()) {
            rawUrl = m_editQuickUri->text().trimmed();
        }
        if(rawUrl.isEmpty()) {
            QKxMessageBox::warning(this, tr("Quick Connect"), tr("URL cannot be empty."));
            if(m_editWebUrl) {
                m_editWebUrl->setFocus();
            }
            return;
        }
#ifdef FOSTERM_ENABLE_WEBVIEW2
        const QString url = WoWebBrowserUtil::normalizeUrl(rawUrl);
#else
        const QString url = rawUrl;
#endif
        HostInfo hi;
        hi.type = WebBrowser;
        hi.host = url;
        hi.port = url.startsWith(QLatin1String("http://"), Qt::CaseInsensitive) ? 80 : 443;

        {
            QVariantMap entry;
            entry.insert("openType", EOT_WEB);
            entry.insert("protocol", protocolLabel(EOT_WEB));
            entry.insert("host", url);
            entry.insert("port", hi.port);
            entry.insert("display", QString("[Web] %1").arg(url));
            QWoSetting::addQuickConnectHistory(entry);
            refreshHistory();
        }

        QString targetName;
        if(m_chkSaveSession->isChecked()) {
            QString customName = m_editSessionName->text().trimmed();
            if(customName.isEmpty()) {
                customName = buildAutoSessionName(hi);
                QString base = customName;
                int idx = 2;
                while(QWoSshConf::instance()->exists(customName)) {
                    customName = QString("%1-%2").arg(base).arg(idx++);
                }
            }
            if(customName.contains(';')) {
                QKxMessageBox::warning(this, tr("Quick Connect"), tr("Session name cannot contain semicolon (;)."));
                return;
            }
            if(QWoSshConf::instance()->exists(customName)) {
                QKxMessageBox::warning(this, tr("Quick Connect"), tr("A session with this name already exists. Please choose another name."));
                m_editSessionName->setFocus();
                return;
            }
            hi.name = customName;
            hi.group = m_comboGroup->currentText().isEmpty() ? QStringLiteral("Default") : m_comboGroup->currentText();
            hi.memo = m_editMemo->text().trimmed();
            if(!QWoHostListModel::instance()->modifyOrAppend(hi)) {
                QKxMessageBox::warning(this, tr("Quick Connect"), tr("Failed to save session to database."));
                return;
            }
            QWoHostTreeModel::instance()->refreshList();
            targetName = hi.name;
            emit sessionSaved(targetName);
        }else{
            hi.name = buildAutoSessionName(hi);
            hi.group = QStringLiteral("QuickConnect");
            targetName = QWoSshConf::instance()->registerTempHost(hi);
        }

        emit readyToConnect(targetName, EOT_WEB);
        emit connectTriggered();
        return;
    }

    // Remote protocols: if user typed directly into Quick URI box without pressing Enter, parse it first
    if(m_editHost->text().trimmed().isEmpty() && !m_editQuickUri->text().trimmed().isEmpty()) {
        onParseUriClicked();
    }

    HostInfo hi;
    hi.type = openTypeToHostType(m_currentOpenType);
    hi.host = m_editHost->text().trimmed();
    hi.port = m_editPort->text().trimmed().toInt();
    hi.user = m_editUser->text().trimmed();
    QWoCredentialVault::recordUsername(hi.user);

    if(hi.host.isEmpty()) {
        QKxMessageBox::warning(this, tr("Quick Connect"), tr("Host address cannot be empty."));
        m_editHost->setFocus();
        return;
    }
    if(hi.port < 1 || hi.port > 65535) {
        QKxMessageBox::warning(this, tr("Quick Connect"), tr("Port must be between 1 and 65535."));
        m_editPort->setFocus();
        return;
    }

    bool isSshFamily = (m_currentOpenType == EOT_SSH || m_currentOpenType == EOT_SFTP);
    if(isSshFamily && hi.user.isEmpty()) {
        QKxMessageBox::warning(this, tr("Quick Connect"), tr("Username cannot be empty for SSH/SFTP."));
        m_editUser->setFocus();
        return;
    }

    if(isSshFamily) {
        int authIdx = m_comboAuth->currentIndex();
        if(authIdx == 1) {
            hi.password = m_editPassword->text();
        }else if(authIdx == 2) {
            hi.identityFile = m_editIdentity->text().trimmed();
            if(hi.identityFile.isEmpty()) {
                QKxMessageBox::warning(this, tr("Quick Connect"), tr("Please select an identity key file."));
                return;
            }
        }
        hi.proxyJump = m_editProxyJump->text().trimmed();
    }else if(m_currentOpenType == EOT_VNC) {
        hi.user.clear();
        hi.password = m_editPassword->text();
    }else{
        hi.password = m_editPassword->text();
    }

    // Record in Quick Connect history (password is stripped by QWoSetting::addQuickConnectHistory)
    {
        QVariantMap entry;
        entry.insert("openType", m_currentOpenType);
        entry.insert("protocol", protocolLabel(m_currentOpenType));
        entry.insert("host", hi.host);
        entry.insert("port", hi.port);
        entry.insert("user", hi.user);
        entry.insert("identityFile", hi.identityFile);
        entry.insert("proxyJump", hi.proxyJump);
        entry.insert("authType", isSshFamily ? m_comboAuth->currentIndex() : 1);
        QString disp = hi.user.isEmpty()
            ? QString("[%1] %2:%3").arg(protocolLabel(m_currentOpenType), hi.host).arg(hi.port)
            : QString("[%1] %2@%3:%4").arg(protocolLabel(m_currentOpenType), hi.user, hi.host).arg(hi.port);
        entry.insert("display", disp);
        QWoSetting::addQuickConnectHistory(entry);
        refreshHistory();
    }

    QString targetName;
    if(m_chkSaveSession->isChecked()) {
        // Save permanently to SQLite session store
        QString customName = m_editSessionName->text().trimmed();
        if(customName.isEmpty()) {
            customName = buildAutoSessionName(hi);
            QString base = customName;
            int idx = 2;
            while(QWoSshConf::instance()->exists(customName)) {
                customName = QString("%1-%2").arg(base).arg(idx++);
            }
        }
        if(customName.contains(';')) {
            QKxMessageBox::warning(this, tr("Quick Connect"), tr("Session name cannot contain semicolon (;)."));
            return;
        }
        if(QWoSshConf::instance()->exists(customName)) {
            QKxMessageBox::warning(this, tr("Quick Connect"), tr("A session with this name already exists. Please choose another name."));
            m_editSessionName->setFocus();
            return;
        }
        hi.name = customName;
        hi.group = m_comboGroup->currentText().isEmpty() ? QStringLiteral("Default") : m_comboGroup->currentText();
        hi.memo = m_editMemo->text().trimmed();
        if(!QWoHostListModel::instance()->modifyOrAppend(hi)) {
            QKxMessageBox::warning(this, tr("Quick Connect"), tr("Failed to save session to database."));
            return;
        }
        QWoHostTreeModel::instance()->refreshList();
        targetName = hi.name;
        emit sessionSaved(targetName);
    }else{
        // Ephemeral / temporary session (WindTerm Quick Connect without saving)
        hi.name = buildAutoSessionName(hi);
        hi.group = QStringLiteral("QuickConnect");
        targetName = QWoSshConf::instance()->registerTempHost(hi);
    }

    if(m_editPassword) {
        m_editPassword->clear();
    }
    emit readyToConnect(targetName, m_currentOpenType);
    emit connectTriggered();
}
