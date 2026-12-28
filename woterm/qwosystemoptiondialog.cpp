/*******************************************************************************************
*
* Copyright (C) 2023 Guangzhou AoYiDuo Network Technology Co.,Ltd. All Rights Reserved.
*
* Contact: http://www.aoyiduo.com
*
*   this file is used under the terms of the Apache License, Version 2.0
* more information follow the website: https://www.apache.org/licenses/LICENSE-2.0.txt
*
*******************************************************************************************/

#include "qwosystemoptiondialog.h"
#include "ui_qwosystemoptiondialog.h"

#include "qwosetting.h"
#include "qwotheme.h"
#include "qwocommandhistory.h"
#include "qwosessionttyproperty.h"
#include "qwoquickcommandbar.h"
#include "qwodbmigratedialog.h"
#include "qwomainwindow.h"
#include "qwosshconf.h"
#include "qwohostlistmodel.h"
#include "qwohosttreemodel.h"
#include "qkxmessagebox.h"

#include <QStringListModel>
#include <QComboBox>
#include <QDebug>
#include <QMessageBox>
#include <QTabWidget>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QFormLayout>
#include <QGroupBox>
#include <QRadioButton>
#include <QCheckBox>
#include <QLabel>
#include <QPushButton>
#include <QToolButton>
#include <QScrollArea>
#include <QKeySequenceEdit>
#include <QKeyEvent>
#include <QDoubleSpinBox>
#include <QSpinBox>
#include <QIcon>
#include <QPainter>
#include <QPixmap>

namespace {

QIcon makeColorSwatchIcon(const QColor &topBar, const QColor &bg)
{
    QPixmap pm(14, 14);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(topBar);
    p.setBrush(bg);
    p.drawRoundedRect(QRectF(1.0, 1.0, 12.0, 12.0), 2.5, 2.5);
    p.fillRect(QRect(2, 2, 10, 3), topBar);
    p.end();
    return QIcon(pm);
}

class ShortcutCaptureEdit : public QKeySequenceEdit
{
public:
    explicit ShortcutCaptureEdit(QWidget *parent = nullptr)
        : QKeySequenceEdit(parent)
    {
        setToolTip(QWoSystemOptionDialog::tr("Click and press the desired key combination"));
    }

protected:
    bool event(QEvent *ev) override
    {
        if(ev->type() == QEvent::ShortcutOverride || ev->type() == QEvent::KeyPress) {
            QKeyEvent *ke = static_cast<QKeyEvent*>(ev);
            int key = ke->key();
            if(key == Qt::Key_Tab || key == Qt::Key_Backtab) {
                Qt::KeyboardModifiers mods = ke->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier | Qt::AltModifier | Qt::MetaModifier);
                if(mods != Qt::NoModifier) {
                    if(ev->type() == QEvent::KeyPress) {
                        if(key == Qt::Key_Backtab) {
                            key = Qt::Key_Tab;
                            mods |= Qt::ShiftModifier;
                        }
                        setKeySequence(QKeySequence(key | static_cast<int>(mods)));
                    }
                    ev->accept();
                    return true;
                }
            }
        }
        return QKeySequenceEdit::event(ev);
    }

    void keyPressEvent(QKeyEvent *ev) override
    {
        int key = ev->key();
        if(key == Qt::Key_Control || key == Qt::Key_Shift || key == Qt::Key_Alt
           || key == Qt::Key_Meta || key == Qt::Key_unknown) {
            ev->accept();
            return;
        }
        Qt::KeyboardModifiers mods = ev->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier | Qt::AltModifier | Qt::MetaModifier);
        if(key == Qt::Key_Backtab) {
            key = Qt::Key_Tab;
            mods |= Qt::ShiftModifier;
        }
        if(mods == Qt::NoModifier && (key == Qt::Key_Escape)) {
            ev->ignore();
            return;
        }
        setKeySequence(QKeySequence(key | static_cast<int>(mods)));
        ev->accept();
    }
};

} // namespace

QWoSystemOptionDialog::QWoSystemOptionDialog(QWidget *parent) :
    QDialog(parent),
    ui(new Ui::QWoSystemOptionDialog)
{
    Qt::WindowFlags flags = windowFlags();
    setWindowFlags(flags &~Qt::WindowContextHelpButtonHint);
    ui->setupUi(this);

    setWindowTitle(tr("System options"));

    m_langs = QWoSetting::allLanguages();
    ui->langChooser->setModel(new QStringListModel(m_langs.keys(), this));
    QString lang = QWoSetting::languageFileName();
    if(m_langs.values().contains(lang)) {
        QString name = m_langs.key(lang);
        ui->langChooser->setCurrentText(name);
    }

    QWoTheme *theme = QWoTheme::instance();
    m_skins = theme->skinFriendNames();
    ui->skinChooser->setModel(new QStringListModel(m_skins.values(), this));
    QString uname = theme->skinUniqueName();
    if(m_skins.contains(uname)) {
        QString friendName = m_skins.value(uname);
        ui->skinChooser->setCurrentText(friendName);
    }

    // Reorganize dialog into 4 clean tabs: General, Tabs & Sidebars, Terminal & Mouse, Shortcuts
    QTabWidget *tabs = new QTabWidget(this);

    // Tab 1: General (Language, Skin, App Icon, Import & Migration)
    {
        QScrollArea *genScroll = new QScrollArea(tabs);
        genScroll->setWidgetResizable(true);
        genScroll->setFrameShape(QFrame::NoFrame);

        QWidget *tabGeneral = new QWidget(genScroll);
        QVBoxLayout *lay = new QVBoxLayout(tabGeneral);
        lay->setContentsMargins(12, 12, 12, 12);
        lay->setSpacing(10);

        ui->verticalLayout->removeWidget(ui->groupBox_4);
        ui->verticalLayout->removeWidget(ui->groupBox_5);
        ui->verticalLayout->removeWidget(ui->label_4);
        ui->groupBox_4->setParent(tabGeneral);
        ui->groupBox_5->setParent(tabGeneral);
        ui->label_4->setParent(tabGeneral);

        lay->addWidget(ui->groupBox_4);
        lay->addWidget(ui->groupBox_5);
        lay->addWidget(ui->label_4);

        QGroupBox *grpAppIcon = new QGroupBox(tr("Application Icon"), tabGeneral);
        QHBoxLayout *iconLay = new QHBoxLayout(grpAppIcon);
        iconLay->setSpacing(10);
        m_lblAppIconPreview = new QLabel(grpAppIcon);
        m_lblAppIconPreview->setFixedSize(36, 36);
        m_lblAppIconPreview->setAlignment(Qt::AlignCenter);

        m_cmbAppIcon = new QComboBox(grpAppIcon);
        m_cmbAppIcon->setIconSize(QSize(20, 20));
        m_cmbAppIcon->setMinimumWidth(200);
        m_cmbAppIcon->addItem(QIcon(QWoSetting::appIconResourcePath(QStringLiteral("default"))),
                              tr("FOSTerm Default"), QStringLiteral("default"));
        m_cmbAppIcon->addItem(QIcon(QWoSetting::appIconResourcePath(QStringLiteral("eclipse"))),
                              tr("Eclipse Astrolabe"), QStringLiteral("eclipse"));
        m_cmbAppIcon->addItem(QIcon(QWoSetting::appIconResourcePath(QStringLiteral("warp"))),
                              tr("Warp Crystal"), QStringLiteral("warp"));
        int appIconIdx = m_cmbAppIcon->findData(QWoSetting::appIconStyle());
        m_cmbAppIcon->setCurrentIndex(appIconIdx >= 0 ? appIconIdx : 0);

        auto refreshIconPreview = [this]() {
            if(m_lblAppIconPreview && m_cmbAppIcon) {
                QString key = m_cmbAppIcon->currentData().toString();
                QPixmap pm(QWoSetting::appIconResourcePath(key));
                m_lblAppIconPreview->setPixmap(pm.scaled(36, 36, Qt::KeepAspectRatio, Qt::SmoothTransformation));
            }
        };
        refreshIconPreview();
        QObject::connect(m_cmbAppIcon, static_cast<void(QComboBox::*)(int)>(&QComboBox::currentIndexChanged),
                         this, [refreshIconPreview](int) { refreshIconPreview(); });

        QLabel *lblAppIconHint = new QLabel(
            tr("Updates window, taskbar, and tray icon immediately."), grpAppIcon);
        lblAppIconHint->setWordWrap(true);

        iconLay->addWidget(m_lblAppIconPreview);
        iconLay->addWidget(m_cmbAppIcon);
        iconLay->addWidget(lblAppIconHint, 1);
        lay->addWidget(grpAppIcon);

        QGroupBox *grpUiFont = new QGroupBox(tr("Interface Font Size"), tabGeneral);
        QHBoxLayout *uiFontLay = new QHBoxLayout(grpUiFont);
        uiFontLay->setSpacing(10);
        m_cmbUiFontSize = new QComboBox(grpUiFont);
        m_cmbUiFontSize->setMinimumWidth(200);
        m_cmbUiFontSize->addItem(tr("9 pt (Default)"), 9);
        m_cmbUiFontSize->addItem(tr("10 pt (Medium)"), 10);
        m_cmbUiFontSize->addItem(tr("11 pt (Large)"), 11);
        m_cmbUiFontSize->addItem(tr("12 pt (Extra Large)"), 12);
        int curUiPt = QWoSetting::uiFontSize();
        int uiPtIdx = m_cmbUiFontSize->findData(curUiPt);
        m_cmbUiFontSize->setCurrentIndex(uiPtIdx >= 0 ? uiPtIdx : 0);
        QLabel *lblUiFontHint = new QLabel(
            tr("Adjusts menu bar, toolbar, tabs, sidebar, status bar, and dialogs immediately."), grpUiFont);
        lblUiFontHint->setWordWrap(true);
        uiFontLay->addWidget(m_cmbUiFontSize);
        uiFontLay->addWidget(lblUiFontHint, 1);
        lay->addWidget(grpUiFont);

        QGroupBox *grpQuickImport = new QGroupBox(tr("Import & Migration"), tabGeneral);
        QVBoxLayout *qiLay = new QVBoxLayout(grpQuickImport);
        qiLay->setSpacing(6);
        QLabel *lblQiDesc = new QLabel(
            tr("Migrate saved sessions from WindTerm, XShell, or SecureCRT, or import SecureCRT Button Bar (.ini) commands into the bottom Quick Command Bar."),
            grpQuickImport);
        lblQiDesc->setWordWrap(true);
        qiLay->addWidget(lblQiDesc);

        QHBoxLayout *qiBtnRow = new QHBoxLayout();
        QPushButton *btnMigrateSessions = new QPushButton(tr("Migrate Sessions (WindTerm / XShell / SecureCRT)..."), grpQuickImport);
        QPushButton *btnImportCrt = new QPushButton(tr("Import SecureCRT Button Bar (.ini)..."), grpQuickImport);
        qiBtnRow->addWidget(btnMigrateSessions);
        qiBtnRow->addWidget(btnImportCrt);
        qiBtnRow->addStretch(1);
        qiLay->addLayout(qiBtnRow);
        QObject::connect(btnMigrateSessions, SIGNAL(clicked()), this, SLOT(onMigrateSessions()));
        QObject::connect(btnImportCrt, SIGNAL(clicked()), this, SLOT(onImportCrtButtonBar()));

        lay->addWidget(grpQuickImport);

        const int legacyRecoverable = QWoSshConf::instance()->recoverableLegacyGroupCount();
        if(legacyRecoverable > 0) {
            QGroupBox *grpLegacyRecover = new QGroupBox(tr("Legacy Session Groups Recovery"), tabGeneral);
            QVBoxLayout *lrLay = new QVBoxLayout(grpLegacyRecover);
            lrLay->setSpacing(6);
            QLabel *lblLrDesc = new QLabel(
                tr("Detected %1 session(s) in Default group that still have a legacy group path from an earlier database version. "
                   "You can optionally restore their legacy groups without modifying sessions already assigned to other groups.").arg(legacyRecoverable),
                grpLegacyRecover);
            lblLrDesc->setWordWrap(true);
            lrLay->addWidget(lblLrDesc);
            QHBoxLayout *lrBtnRow = new QHBoxLayout();
            QPushButton *btnRecover = new QPushButton(tr("Restore Legacy Groups (%1)...").arg(legacyRecoverable), grpLegacyRecover);
            lrBtnRow->addWidget(btnRecover);
            lrBtnRow->addStretch(1);
            lrLay->addLayout(lrBtnRow);
            QObject::connect(btnRecover, SIGNAL(clicked()), this, SLOT(onRecoverLegacyGroups()));
            lay->addWidget(grpLegacyRecover);
        }

        lay->addStretch(1);

        genScroll->setWidget(tabGeneral);
        tabs->addTab(genScroll, tr("General"));
    }

    // Tab 2: Tabs & Sidebars (Tab Bar behavior, Sidebar state & SFTP panel)
    {
        QScrollArea *layoutScroll = new QScrollArea(tabs);
        layoutScroll->setWidgetResizable(true);
        layoutScroll->setFrameShape(QFrame::NoFrame);

        QWidget *tabLayout = new QWidget(layoutScroll);
        QVBoxLayout *lay = new QVBoxLayout(tabLayout);
        lay->setContentsMargins(12, 12, 12, 12);
        lay->setSpacing(12);

        QGroupBox *grpTabBar = new QGroupBox(tr("Tab Bar"), tabLayout);
        QVBoxLayout *tabBarVBox = new QVBoxLayout(grpTabBar);
        tabBarVBox->setSpacing(8);

        QHBoxLayout *tabBarLay = new QHBoxLayout();
        tabBarLay->setSpacing(8);

        QLabel *lblHover = new QLabel(tr("Switch tab after hovering:"), grpTabBar);
        m_spinTabHoverSec = new QDoubleSpinBox(grpTabBar);
        m_spinTabHoverSec->setRange(0.0, 5.0);
        m_spinTabHoverSec->setDecimals(2);
        m_spinTabHoverSec->setSingleStep(0.10);
        m_spinTabHoverSec->setSuffix(tr(" s"));
        m_spinTabHoverSec->setSpecialValueText(tr("Off (0 s)"));
        m_spinTabHoverSec->setMinimumWidth(120);
        m_spinTabHoverSec->setToolTip(
            tr("Automatically switch to a tab after hovering the mouse cursor over it for the specified duration. Set to 0 to disable."));
        m_spinTabHoverSec->setValue(QWoSetting::tabHoverSwitchDelayMs() / 1000.0);

        QLabel *lblHoverHint = new QLabel(tr("(0 = Off)"), grpTabBar);
        tabBarLay->addWidget(lblHover);
        tabBarLay->addWidget(m_spinTabHoverSec);
        tabBarLay->addWidget(lblHoverHint);
        tabBarLay->addStretch(1);
        tabBarVBox->addLayout(tabBarLay);

        m_chkTabOutputActivity = new QCheckBox(
            tr("Highlight background tab when new terminal output arrives"),
            grpTabBar);
        m_chkTabOutputActivity->setToolTip(
            tr("Highlights an inactive tab when new output arrives, and restores it once you switch to that tab."));
        const bool activityOn = QWoSetting::tabOutputActivityHighlight();
        m_chkTabOutputActivity->setChecked(activityOn);
        tabBarVBox->addWidget(m_chkTabOutputActivity);

        QHBoxLayout *actStyleLay = new QHBoxLayout();
        actStyleLay->setContentsMargins(20, 0, 0, 0);
        actStyleLay->setSpacing(8);
        QLabel *lblActStyle = new QLabel(tr("Highlight color style:"), grpTabBar);
        m_cmbTabActivityStyle = new QComboBox(grpTabBar);
        m_cmbTabActivityStyle->setMinimumWidth(190);
        m_cmbTabActivityStyle->addItem(makeColorSwatchIcon(QColor("#4B9CFF"), QColor("#1D2A3A")),
                                       tr("Ocean Blue (Default)"), QStringLiteral("blue"));
        m_cmbTabActivityStyle->addItem(makeColorSwatchIcon(QColor("#3FB950"), QColor("#1E2E26")),
                                       tr("Forest Green"), QStringLiteral("green"));
        m_cmbTabActivityStyle->addItem(makeColorSwatchIcon(QColor("#D29922"), QColor("#2F2A1F")),
                                       tr("Champagne Amber"), QStringLiteral("amber"));
        m_cmbTabActivityStyle->addItem(makeColorSwatchIcon(QColor("#39A7B2"), QColor("#1C2E32")),
                                       tr("Quiet Teal"), QStringLiteral("teal"));
        m_cmbTabActivityStyle->addItem(makeColorSwatchIcon(QColor("#9E7CF2"), QColor("#292436")),
                                       tr("Muted Lavender"), QStringLiteral("lavender"));
        m_cmbTabActivityStyle->addItem(makeColorSwatchIcon(QColor("#3FB950"), QColor("#32363E")),
                                       tr("Minimal Graphite"), QStringLiteral("graphite"));
        int styleIdx = m_cmbTabActivityStyle->findData(QWoSetting::tabOutputActivityStyle());
        m_cmbTabActivityStyle->setCurrentIndex(styleIdx >= 0 ? styleIdx : 0);
        m_cmbTabActivityStyle->setEnabled(activityOn);
        QObject::connect(m_chkTabOutputActivity, &QCheckBox::toggled, m_cmbTabActivityStyle, &QWidget::setEnabled);

        actStyleLay->addWidget(lblActStyle);
        actStyleLay->addWidget(m_cmbTabActivityStyle);
        actStyleLay->addStretch(1);
        tabBarVBox->addLayout(actStyleLay);

        QHBoxLayout *dblClickLay = new QHBoxLayout();
        dblClickLay->setSpacing(8);
        QLabel *lblDblClick = new QLabel(tr("Double-click tab action:"), grpTabBar);
        m_cmbTabDoubleClickAction = new QComboBox(grpTabBar);
        m_cmbTabDoubleClickAction->setMinimumWidth(190);
        m_cmbTabDoubleClickAction->addItem(tr("None (Default)"), QStringLiteral("none"));
        m_cmbTabDoubleClickAction->addItem(tr("Duplicate Tab (Clone Session)"), QStringLiteral("duplicate"));
        m_cmbTabDoubleClickAction->addItem(tr("Close Tab"), QStringLiteral("close"));
        int dblIdx = m_cmbTabDoubleClickAction->findData(QWoSetting::tabDoubleClickAction());
        m_cmbTabDoubleClickAction->setCurrentIndex(dblIdx >= 0 ? dblIdx : 0);
        m_cmbTabDoubleClickAction->setToolTip(
            tr("Action performed when double-clicking an existing tab (double-clicking empty tab bar space always opens a local shell)."));
        dblClickLay->addWidget(lblDblClick);
        dblClickLay->addWidget(m_cmbTabDoubleClickAction);
        dblClickLay->addStretch(1);
        tabBarVBox->addLayout(dblClickLay);

        m_chkRestoreTabs = new QCheckBox(
            tr("Restore previously open tabs automatically on startup"), grpTabBar);
        m_chkRestoreTabs->setChecked(QWoSetting::restoreTabsOnStartup());
        m_chkRestoreTabs->setToolTip(
            tr("Remember open sessions, local shells, and Web tabs when closing FOSTerm and reopen them next time."));
        tabBarVBox->addWidget(m_chkRestoreTabs);

        lay->addWidget(grpTabBar);

        QGroupBox *grpSidebars = new QGroupBox(tr("Sidebars & SFTP"), tabLayout);
        QVBoxLayout *sideLay = new QVBoxLayout(grpSidebars);
        sideLay->setSpacing(6);

        m_chkPerTabSidebar = new QCheckBox(
            tr("Remember left/right sidebar visibility independently per tab"), grpSidebars);
        m_chkPerTabSidebar->setChecked(QWoSetting::perTabSidebarState());
        QLabel *lblPerTabSidebarHint = new QLabel(
            tr("When unchecked (default), sidebars follow a shared global state across tabs, while the SFTP sidebar still auto-hides on non-SSH tabs (e.g., Web, RDP)."),
            grpSidebars);
        lblPerTabSidebarHint->setWordWrap(true);
        sideLay->addWidget(m_chkPerTabSidebar);
        sideLay->addWidget(lblPerTabSidebarHint);

        sideLay->addSpacing(4);

        m_chkAutoConnectSftp = new QCheckBox(
            tr("Auto-connect right SFTP panel when opening SSH sessions"), grpSidebars);
        m_chkAutoConnectSftp->setChecked(QWoSetting::autoConnectSftpPanel());
        QLabel *lblSftpOptHint = new QLabel(
            tr("Leave unchecked for Cisco/Huawei and other network devices that only allow SSH shell; you can still click \"Connect SFTP\" in the panel whenever needed."),
            grpSidebars);
        lblSftpOptHint->setWordWrap(true);
        sideLay->addWidget(m_chkAutoConnectSftp);
        sideLay->addWidget(lblSftpOptHint);

        lay->addWidget(grpSidebars);

        QGroupBox *grpQuickCmd = new QGroupBox(tr("Quick Command Bar"), tabLayout);
        QVBoxLayout *qcLay = new QVBoxLayout(grpQuickCmd);
        qcLay->setSpacing(6);

        QHBoxLayout *qcWidthRow = new QHBoxLayout();
        qcWidthRow->setSpacing(8);
        QLabel *lblQcWidth = new QLabel(tr("Button width:"), grpQuickCmd);
        m_spinQuickCmdBtnWidth = new QSpinBox(grpQuickCmd);
        m_spinQuickCmdBtnWidth->setRange(20, 300);
        m_spinQuickCmdBtnWidth->setSingleStep(10);
        m_spinQuickCmdBtnWidth->setSuffix(tr(" px"));
        m_spinQuickCmdBtnWidth->setSpecialValueText(tr("Auto (Fit Text)"));
        m_spinQuickCmdBtnWidth->setKeyboardTracking(false);
        m_spinQuickCmdBtnWidth->setMinimumWidth(145);
        const int qcSavedW = QWoSetting::quickCommandButtonWidth();
        m_spinQuickCmdBtnWidth->setValue(qcSavedW > 0 ? qcSavedW : 20);
        m_spinQuickCmdBtnWidth->setToolTip(
            tr("Set a custom width (24–300 px) for bottom Quick Command Bar buttons, or choose Auto to fit each button's label."));

        m_chkQuickCmdBtnFixed = new QCheckBox(
            tr("Fixed uniform width (truncate long labels with ellipsis)"), grpQuickCmd);
        m_chkQuickCmdBtnFixed->setChecked(QWoSetting::quickCommandButtonFixedWidth());
        m_chkQuickCmdBtnFixed->setEnabled(qcSavedW > 0);
        QObject::connect(m_spinQuickCmdBtnWidth, static_cast<void(QSpinBox::*)(int)>(&QSpinBox::valueChanged),
                         this, [this](int v) {
            if(m_chkQuickCmdBtnFixed) {
                m_chkQuickCmdBtnFixed->setEnabled(v > 20);
            }
        });

        qcWidthRow->addWidget(lblQcWidth);
        qcWidthRow->addWidget(m_spinQuickCmdBtnWidth);
        qcWidthRow->addStretch(1);
        qcLay->addLayout(qcWidthRow);
        qcLay->addWidget(m_chkQuickCmdBtnFixed);

        QLabel *lblQcWidthHint = new QLabel(
            tr("When fixed width is unchecked, the configured width acts as a minimum width so long button labels remain fully visible. You can also adjust this from the Quick Command Bar right-click menu."),
            grpQuickCmd);
        lblQcWidthHint->setWordWrap(true);
        qcLay->addWidget(lblQcWidthHint);

        lay->addWidget(grpQuickCmd);

        QLabel *lblLayoutTip = new QLabel(
            tr("Tab bar and sidebar settings take effect immediately without restarting."), tabLayout);
        lblLayoutTip->setWordWrap(true);
        lay->addWidget(lblLayoutTip);
        lay->addStretch(1);

        layoutScroll->setWidget(tabLayout);
        tabs->addTab(layoutScroll, tr("Tabs && Sidebars"));
    }

    // Tab 3: Terminal & Mouse (Display helpers, Right-click, TUI mouse, Selection & Copy)
    {
        QScrollArea *termScroll = new QScrollArea(tabs);
        termScroll->setWidgetResizable(true);
        termScroll->setFrameShape(QFrame::NoFrame);

        QWidget *tabTerm = new QWidget(termScroll);
        QVBoxLayout *lay = new QVBoxLayout(tabTerm);
        lay->setContentsMargins(12, 12, 12, 12);
        lay->setSpacing(10);

        QGroupBox *grpTermDisplay = new QGroupBox(tr("Terminal Display"), tabTerm);
        QVBoxLayout *tdLay = new QVBoxLayout(grpTermDisplay);
        tdLay->setSpacing(6);
        m_chkOutputHighlight = new QCheckBox(
            tr("Enable terminal output syntax highlighting (timestamps, IPs, URLs, paths, log levels)"),
            grpTermDisplay);
        m_chkOutputHighlight->setToolTip(
            tr("Automatically colorizes plain uncolored terminal output (dates, times, IP/MAC addresses, URLs, paths, ERROR/WARN/OK keywords) while leaving server ANSI colors and full-screen TUI apps untouched. Takes effect immediately."));
        m_chkOutputHighlight->setChecked(QWoSetting::outputHighlightEnabled());
        tdLay->addWidget(m_chkOutputHighlight);

        QHBoxLayout *acRow = new QHBoxLayout();
        acRow->setSpacing(8);
        m_chkAutoComplete = new QCheckBox(
            tr("Enable terminal command auto-completion popup (Tab to complete, Enter to run)"),
            grpTermDisplay);
        m_chkAutoComplete->setToolTip(
            tr("Learns frequently executed shell commands and shows a cursor-following suggestion popup as you type (skips passwords and full-screen TUI apps). Takes effect immediately."));
        m_chkAutoComplete->setChecked(QWoSetting::termAutoCompleteEnabled());
        acRow->addWidget(m_chkAutoComplete, 1);
        QPushButton *btnClearAcHist = new QPushButton(tr("Clear History"), grpTermDisplay);
        btnClearAcHist->setToolTip(tr("Clear all learned terminal command history used by auto-completion"));
        QObject::connect(btnClearAcHist, &QPushButton::clicked, this, [this]() {
            QWoCommandHistory::instance()->clear();
            QKxMessageBox::information(this, tr("Information"), tr("Learned command history has been cleared."));
        });
        acRow->addWidget(btnClearAcHist);
        tdLay->addLayout(acRow);

        lay->addWidget(grpTermDisplay);

        QGroupBox *grpRightClick = new QGroupBox(tr("Terminal Right-Click Behavior"), tabTerm);
        QVBoxLayout *rcLay = new QVBoxLayout(grpRightClick);
        rcLay->setSpacing(8);

        m_radRightClickMenu = new QRadioButton(
            tr("Right-click opens context menu (paste with shortcut, default Ctrl+V)"), grpRightClick);
        m_radRightClickPaste = new QRadioButton(
            tr("Right-click pastes clipboard directly (Shift+Right-click opens context menu)"), grpRightClick);

        bool directPaste = QWoSetting::rightClickDirectPaste();
        m_radRightClickPaste->setChecked(directPaste);
        m_radRightClickMenu->setChecked(!directPaste);

        rcLay->addWidget(m_radRightClickMenu);
        rcLay->addWidget(m_radRightClickPaste);
        lay->addWidget(grpRightClick);

        QGroupBox *grpTuiMouse = new QGroupBox(tr("TUI App Mouse Mode (herdr / tmux / vim / htop)"), tabTerm);
        QVBoxLayout *tuiLay = new QVBoxLayout(grpTuiMouse);
        tuiLay->setSpacing(6);

        m_radTuiPasteMiddleMenu = new QRadioButton(
            tr("Right-click pastes directly; Middle-click (or Alt+Right-click) opens app menu (Recommended)"), grpTuiMouse);
        m_radTuiAppPassthrough = new QRadioButton(
            tr("Right-click opens app menu; Middle-click pastes directly"), grpTuiMouse);
        m_radTuiSinglePasteDoubleApp = new QRadioButton(
            tr("Single right-click pastes (~220ms); Double right-click opens app menu"), grpTuiMouse);

        QString tuiMode = QWoSetting::tuiMouseRightClickMode();
        if(tuiMode == QLatin1String("app_passthrough")) {
            m_radTuiAppPassthrough->setChecked(true);
        }else if(tuiMode == QLatin1String("single_paste_double_app")) {
            m_radTuiSinglePasteDoubleApp->setChecked(true);
        }else{
            m_radTuiPasteMiddleMenu->setChecked(true);
        }

        tuiLay->addWidget(m_radTuiPasteMiddleMenu);
        tuiLay->addWidget(m_radTuiAppPassthrough);
        tuiLay->addWidget(m_radTuiSinglePasteDoubleApp);
        lay->addWidget(grpTuiMouse);

        QGroupBox *grpSelect = new QGroupBox(tr("Selection & Copy"), tabTerm);
        QVBoxLayout *selLay = new QVBoxLayout(grpSelect);
        selLay->setSpacing(8);

        m_chkAutoCopyOnSelect = new QCheckBox(
            tr("Auto-copy selected text to clipboard on mouse release"), grpSelect);
        m_chkAutoCopyOnSelect->setChecked(QWoSetting::autoCopyOnSelect());
        selLay->addWidget(m_chkAutoCopyOnSelect);

        m_chkConfirmMultiLinePaste = new QCheckBox(
            tr("Show preview & edit dialog before pasting multi-line text"), grpSelect);
        m_chkConfirmMultiLinePaste->setChecked(QWoSetting::confirmMultiLinePaste());
        m_chkConfirmMultiLinePaste->setToolTip(
            tr("Prevents accidental multi-line command execution and supports line-by-line delay for switches/routers."));
        selLay->addWidget(m_chkConfirmMultiLinePaste);

        lay->addWidget(grpSelect);

        QLabel *lblTip = new QLabel(
            tr("These terminal and mouse settings take effect immediately on all open terminals without restarting.\n"
               "In TUI mouse mode, hold Shift+Right-Click to open FOSTerm's menu or Shift+Drag to select text locally."),
            tabTerm);
        lblTip->setWordWrap(true);
        lay->addWidget(lblTip);
        lay->addStretch(1);

        termScroll->setWidget(tabTerm);
        tabs->addTab(termScroll, tr("Terminal && Mouse"));
    }

    // Tab 4: Customizable Shortcuts
    {
        QWidget *tabKeys = new QWidget(tabs);
        QVBoxLayout *lay = new QVBoxLayout(tabKeys);
        lay->setContentsMargins(12, 12, 12, 10);
        lay->setSpacing(8);

        QLabel *lblHint = new QLabel(
            tr("Click any shortcut box and press a key combination to customize it. Changes take effect immediately.\n"
               "Tip: Setting Terminal Copy to Ctrl+C smartly copies when text is selected and sends ^C otherwise."),
            tabKeys);
        lblHint->setWordWrap(true);
        lay->addWidget(lblHint);

        QScrollArea *scroll = new QScrollArea(tabKeys);
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);

        QWidget *container = new QWidget(scroll);
        QFormLayout *form = new QFormLayout(container);
        form->setContentsMargins(4, 4, 8, 4);
        form->setSpacing(7);
        form->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);

        struct ShortcutEntry {
            const char *id;
            QString label;
        };
        QList<ShortcutEntry> entries = {
            {"termPaste",          tr("Paste in Terminal:")},
            {"termCopy",           tr("Copy in Terminal:")},
            {"selectAll",          tr("Select All Session Content:")},
            {"copyAll",            tr("Copy All Session Content:")},
            {"findInTerm",         tr("Find in Terminal:")},
            {"clearAll",           tr("Clear Screen & Scrollback:")},
            {"clearScreen",        tr("Clear Screen Only:")},
            {"clearHistory",       tr("Clear Scrollback History:")},
            {"resetTermSize",      tr("Reset Terminal Size:")},
            {"nextTab",            tr("Next Tab (Right):")},
            {"prevTab",            tr("Previous Tab (Left):")},
            {"duplicateTab",       tr("Duplicate Current Tab:")},
            {"closeTab",           tr("Close Current Tab:")},
            {"splitVertical",      tr("Split Pane Vertically:")},
            {"splitHorizontal",    tr("Split Pane Horizontally:")},
            {"sessionOptions",     tr("Session Options:")},
            {"sessionManager",     tr("Session Manager Tab:")},
            {"quickConnect",       tr("Quick Connect:")},
            {"newSession",         tr("New Session:")},
            {"localShell",         tr("Open Default Local Shell:")},
            {"reconnectSession",   tr("Reconnect Current Session:")},
            {"disconnectSession",  tr("Disconnect Current Session:")},
            {"openSftp",           tr("Open SFTP for Current Session:")},
            {"logSession",         tr("Log Session (From Now):")},
            {"toggleCmdInput",     tr("Toggle Command Input Window:")},
            {"toggleQuickCmdBar",  tr("Toggle Quick Command Bar:")},
            {"toggleLeftSidebar",  tr("Toggle Left Sidebar:")},
            {"toggleRightSidebar", tr("Toggle Right Sidebar (SFTP):")},
            {"zoomIn",             tr("Zoom In Terminal:")},
            {"zoomOut",            tr("Zoom Out Terminal:")},
            {"zoomReset",          tr("Reset Terminal Zoom:")},
            {"fullScreen",         tr("Toggle Full Screen:")}
        };

        for(const ShortcutEntry &e : entries) {
            QHBoxLayout *row = new QHBoxLayout();
            row->setContentsMargins(0, 0, 0, 0);
            row->setSpacing(4);

            ShortcutCaptureEdit *edit = new ShortcutCaptureEdit(container);
            QKeySequence curSeq = QWoSetting::customShortcut(QString::fromLatin1(e.id));
            edit->setKeySequence(curSeq);
            edit->setMinimumWidth(190);

            QToolButton *btnClear = new QToolButton(container);
            btnClear->setText(QStringLiteral("×"));
            btnClear->setToolTip(tr("Clear shortcut"));
            btnClear->setFixedSize(24, 24);
            QObject::connect(btnClear, &QToolButton::clicked, edit, &QKeySequenceEdit::clear);

            row->addWidget(edit, 1);
            row->addWidget(btnClear);
            form->addRow(e.label, row);

            m_shortcutEdits.insert(QString::fromLatin1(e.id), edit);
        }

        scroll->setWidget(container);
        lay->addWidget(scroll, 1);

        QHBoxLayout *btnRow = new QHBoxLayout();
        btnRow->setSpacing(8);
        QPushButton *btnReset = new QPushButton(tr("Restore Defaults"), tabKeys);
        QPushButton *btnKeyMap = new QPushButton(tr("Terminal Key Mapping (Backspace / Delete)..."), tabKeys);
        btnRow->addWidget(btnReset);
        btnRow->addStretch(1);
        btnRow->addWidget(btnKeyMap);
        lay->addLayout(btnRow);

        QObject::connect(btnReset, SIGNAL(clicked()), this, SLOT(onRestoreDefaultShortcuts()));
        QObject::connect(btnKeyMap, SIGNAL(clicked()), this, SLOT(onOpenTerminalKeyMapping()));

        tabs->addTab(tabKeys, tr("Shortcuts"));
    }

    ui->verticalLayout->insertWidget(0, tabs, 1);

    QObject::connect(ui->btnSave, SIGNAL(clicked()), this, SLOT(onButtonSaveClicked()));
    QObject::connect(ui->btnCancel, SIGNAL(clicked()), this, SLOT(close()));
    QObject::connect(ui->skinChooser, SIGNAL(currentIndexChanged(QString)), this, SLOT(onSkinCurrentIndexChanged(QString)));

    const QList<QPushButton*> pushButtons = findChildren<QPushButton*>();
    for(QPushButton *b : pushButtons) {
        b->setAutoDefault(false);
        b->setDefault(false);
    }
    ui->btnSave->setAutoDefault(true);
    ui->btnSave->setDefault(true);

    resize(600, 625);
}

QWoSystemOptionDialog::~QWoSystemOptionDialog()
{
    delete ui;
}

QString QWoSystemOptionDialog::language() const
{
    QString lang = ui->langChooser->currentText();
    QString path = m_langs.value(lang);
    if(path.isEmpty()) {
        return QString();
    }
    return path;
}

QString QWoSystemOptionDialog::skin() const
{
    QString name = ui->skinChooser->currentText();
    QString path = m_skins.key(name);
    if(path.isEmpty()) {
        return QString();
    }
    return path;
}

void QWoSystemOptionDialog::onButtonSaveClicked()
{
    if(m_chkOutputHighlight) {
        QWoSetting::setOutputHighlightEnabled(m_chkOutputHighlight->isChecked());
    }
    if(m_chkAutoComplete) {
        QWoSetting::setTermAutoCompleteEnabled(m_chkAutoComplete->isChecked());
    }
    if(m_radRightClickPaste) {
        QWoSetting::setRightClickDirectPaste(m_radRightClickPaste->isChecked());
    }
    if(m_radTuiAppPassthrough && m_radTuiAppPassthrough->isChecked()) {
        QWoSetting::setTuiMouseRightClickMode(QStringLiteral("app_passthrough"));
    }else if(m_radTuiSinglePasteDoubleApp && m_radTuiSinglePasteDoubleApp->isChecked()) {
        QWoSetting::setTuiMouseRightClickMode(QStringLiteral("single_paste_double_app"));
    }else{
        QWoSetting::setTuiMouseRightClickMode(QStringLiteral("paste_middle_menu"));
    }
    if(m_chkAutoCopyOnSelect) {
        QWoSetting::setAutoCopyOnSelect(m_chkAutoCopyOnSelect->isChecked());
    }
    {
        // Clear any stale sessionMouseOverride from global/local/serial defaults so
        // newly opened terminals always inherit the updated System Options mouse settings.
        auto clearMouseOverride = [](QVariantMap &m) -> bool {
            if(!m.contains("sessionMouseOverride") && !m.contains("rkeyDirectPaste") && !m.contains("selectCopy")) {
                return false;
            }
            m.remove("sessionMouseOverride");
            m.remove("rkeyDirectPaste");
            m.remove("selectCopy");
            return true;
        };
        QVariantMap ttyDef = QWoSetting::ttyDefault();
        if(clearMouseOverride(ttyDef)) {
            QWoSetting::setTtyDefault(ttyDef);
        }
        QVariantMap localDef = QWoSetting::localShell();
        if(clearMouseOverride(localDef)) {
            QWoSetting::setLocalShell(localDef);
        }
        QVariantMap serialDef = QWoSetting::serialPort();
        if(clearMouseOverride(serialDef)) {
            QWoSetting::setSerialPort(serialDef);
        }
    }
    if(m_chkConfirmMultiLinePaste) {
        QWoSetting::setConfirmMultiLinePaste(m_chkConfirmMultiLinePaste->isChecked());
    }
    if(m_chkPerTabSidebar) {
        QWoSetting::setPerTabSidebarState(m_chkPerTabSidebar->isChecked());
    }
    if(m_chkAutoConnectSftp) {
        QWoSetting::setAutoConnectSftpPanel(m_chkAutoConnectSftp->isChecked());
    }
    if(m_spinTabHoverSec) {
        QWoSetting::setTabHoverSwitchDelayMs(qRound(m_spinTabHoverSec->value() * 1000.0));
    }
    if(m_spinQuickCmdBtnWidth) {
        const int v = m_spinQuickCmdBtnWidth->value();
        QWoSetting::setQuickCommandButtonWidth(v <= 20 ? 0 : v);
    }
    if(m_chkQuickCmdBtnFixed) {
        QWoSetting::setQuickCommandButtonFixedWidth(m_chkQuickCmdBtnFixed->isChecked());
    }
    if(m_chkTabOutputActivity) {
        QWoSetting::setTabOutputActivityHighlight(m_chkTabOutputActivity->isChecked());
    }
    if(m_cmbTabActivityStyle) {
        QWoSetting::setTabOutputActivityStyle(m_cmbTabActivityStyle->currentData().toString());
    }
    if(m_cmbTabDoubleClickAction) {
        QWoSetting::setTabDoubleClickAction(m_cmbTabDoubleClickAction->currentData().toString());
    }
    if(m_chkRestoreTabs) {
        QWoSetting::setRestoreTabsOnStartup(m_chkRestoreTabs->isChecked());
    }
    if(m_cmbAppIcon) {
        QWoSetting::setAppIconStyle(m_cmbAppIcon->currentData().toString());
    }
    if(m_cmbUiFontSize) {
        QWoSetting::setUiFontSize(m_cmbUiFontSize->currentData().toInt());
    }
    for(auto it = m_shortcutEdits.constBegin(); it != m_shortcutEdits.constEnd(); ++it) {
        if(it.value()) {
            QWoSetting::setCustomShortcut(it.key(), it.value()->keySequence());
        }
    }
    done(QDialog::Accepted);
}

void QWoSystemOptionDialog::onSkinCurrentIndexChanged(const QString &name)
{
    for(auto it = m_skins.begin(); it != m_skins.end(); it++) {
        if(it.value() == name) {
            return;
        }
    }
}

void QWoSystemOptionDialog::onRestoreDefaultShortcuts()
{
    for(auto it = m_shortcutEdits.constBegin(); it != m_shortcutEdits.constEnd(); ++it) {
        if(it.value()) {
            QString def = QWoSetting::defaultShortcut(it.key());
            it.value()->setKeySequence(QKeySequence::fromString(def, QKeySequence::PortableText));
        }
    }
}

void QWoSystemOptionDialog::onOpenTerminalKeyMapping()
{
    QWoSessionTTYProperty dlg(QWoSessionTTYProperty::ETTY_Default, this);
    QVariantMap prop = QWoSetting::ttyDefault();
    dlg.setCustom(prop);
    dlg.selectCategory(1); // Mapped Keys
    dlg.exec();
    QVariantMap result = dlg.result();
    if(!result.isEmpty()) {
        QWoSetting::setTtyDefault(result);
    }
}

void QWoSystemOptionDialog::onImportCrtButtonBar()
{
    if(QWoQuickCommandBar::importFromCrtButtonBar(this)) {
        if(QWoMainWindow *mw = QWoMainWindow::instance()) {
            mw->reloadQuickCommandBar(true);
        }
    }
}

void QWoSystemOptionDialog::onMigrateSessions()
{
    QWoDBMigrateDialog dlg(this, QWoDBMigrateDialog::SourceWindTermFile);
    dlg.exec();
    QWoHostListModel::instance()->refreshList();
    QWoHostTreeModel::instance()->refreshList();
}

void QWoSystemOptionDialog::onRecoverLegacyGroups()
{
    int count = QWoSshConf::instance()->recoverableLegacyGroupCount();
    if(count <= 0) {
        QKxMessageBox::information(this, tr("Legacy Session Groups Recovery"),
                                   tr("No legacy session groups need recovery."));
        return;
    }
    QMessageBox::StandardButton ret = QKxMessageBox::question(
        this,
        tr("Legacy Session Groups Recovery"),
        tr("Restore legacy groups for %1 session(s) currently in 'Default'? Sessions already in custom groups will not be modified.").arg(count),
        QMessageBox::Yes | QMessageBox::No);
    if(ret != QMessageBox::Yes) {
        return;
    }
    int updated = QWoSshConf::instance()->recoverLegacyGroupsFromPath();
    if(updated < 0) {
        QKxMessageBox::warning(this, tr("Legacy Session Groups Recovery"),
                               tr("Failed to restore legacy session groups."));
        return;
    }
    QWoHostListModel::instance()->refreshList();
    QWoHostTreeModel::instance()->refreshList();
    QKxMessageBox::information(this, tr("Legacy Session Groups Recovery"),
                               tr("Successfully restored legacy groups for %1 session(s).").arg(updated));
    if(QPushButton *btn = qobject_cast<QPushButton*>(sender())) {
        btn->setEnabled(false);
    }
}
