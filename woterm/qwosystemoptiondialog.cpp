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
#include "qwosessionttyproperty.h"
#include "qwoquickcommandbar.h"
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

namespace {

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
    ui(new Ui::QWoSystemOptionDialog),
    m_modeChangedByUser(false),
    m_initRightClickDirectPaste(false),
    m_initAutoCopyOnSelect(true),
    m_initTabHoverDelayMs(0)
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

    // Reorganize dialog into 3 clean tabs: General, Mouse & Copy/Paste, Shortcuts
    QTabWidget *tabs = new QTabWidget(this);

    // Tab 1: General (Operation Mode, Language & Skin)
    {
        QWidget *tabGeneral = new QWidget(tabs);
        QVBoxLayout *lay = new QVBoxLayout(tabGeneral);
        lay->setContentsMargins(12, 12, 12, 12);
        lay->setSpacing(10);

        QGroupBox *grpMode = new QGroupBox(tr("Operation Mode"), tabGeneral);
        QVBoxLayout *modeLay = new QVBoxLayout(grpMode);
        modeLay->setSpacing(6);

        QHBoxLayout *modeRow = new QHBoxLayout();
        modeRow->setSpacing(14);
        m_radModeDefault = new QRadioButton(tr("FOSTerm Default"), grpMode);
        m_radModeWindTerm = new QRadioButton(tr("WindTerm Mode"), grpMode);
        m_radModeSecureCrt = new QRadioButton(tr("SecureCRT Mode"), grpMode);
        modeRow->addWidget(m_radModeDefault);
        modeRow->addWidget(m_radModeWindTerm);
        modeRow->addWidget(m_radModeSecureCrt);
        modeRow->addStretch(1);
        modeLay->addLayout(modeRow);

        m_lblModeDesc = new QLabel(grpMode);
        m_lblModeDesc->setWordWrap(true);
        modeLay->addWidget(m_lblModeDesc);

        QString curMode = QWoSetting::operationMode();
        if(curMode == QLatin1String("windterm")) {
            m_radModeWindTerm->setChecked(true);
        }else if(curMode == QLatin1String("securecrt")) {
            m_radModeSecureCrt->setChecked(true);
        }else{
            m_radModeDefault->setChecked(true);
            curMode = QStringLiteral("default");
        }
        m_initialOperationMode = curMode;
        updateOperationModeDescription(curMode);

        QObject::connect(m_radModeDefault, SIGNAL(clicked()), this, SLOT(onOperationModeClicked()));
        QObject::connect(m_radModeWindTerm, SIGNAL(clicked()), this, SLOT(onOperationModeClicked()));
        QObject::connect(m_radModeSecureCrt, SIGNAL(clicked()), this, SLOT(onOperationModeClicked()));

        ui->verticalLayout->removeWidget(ui->groupBox_4);
        ui->verticalLayout->removeWidget(ui->groupBox_5);
        ui->verticalLayout->removeWidget(ui->label_4);
        ui->groupBox_4->setParent(tabGeneral);
        ui->groupBox_5->setParent(tabGeneral);
        ui->label_4->setParent(tabGeneral);

        lay->addWidget(grpMode);
        lay->addWidget(ui->groupBox_4);
        lay->addWidget(ui->groupBox_5);
        lay->addWidget(ui->label_4);

        QGroupBox *grpQuickImport = new QGroupBox(tr("Quick Commands Import"), tabGeneral);
        QVBoxLayout *qiLay = new QVBoxLayout(grpQuickImport);
        qiLay->setSpacing(6);
        QLabel *lblQiDesc = new QLabel(
            tr("Import quick command buttons from a SecureCRT Button Bar file (e.g. ButtonBarV4.ini or any custom .ini) into the bottom Quick Command Bar."),
            grpQuickImport);
        lblQiDesc->setWordWrap(true);
        qiLay->addWidget(lblQiDesc);

        QHBoxLayout *qiBtnRow = new QHBoxLayout();
        QPushButton *btnImportCrt = new QPushButton(tr("Import SecureCRT Button Bar (.ini)..."), grpQuickImport);
        qiBtnRow->addWidget(btnImportCrt);
        qiBtnRow->addStretch(1);
        qiLay->addLayout(qiBtnRow);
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

        tabs->addTab(tabGeneral, tr("General"));
    }

    // Tab 2: Mouse & Copy/Paste habits
    {
        QWidget *tabMouse = new QWidget(tabs);
        QVBoxLayout *lay = new QVBoxLayout(tabMouse);
        lay->setContentsMargins(12, 12, 12, 12);
        lay->setSpacing(12);

        QGroupBox *grpRightClick = new QGroupBox(tr("Terminal Right-Click Behavior"), tabMouse);
        QVBoxLayout *rcLay = new QVBoxLayout(grpRightClick);
        rcLay->setSpacing(8);

        m_radRightClickMenu = new QRadioButton(
            tr("Right-click opens context menu (paste with shortcut, default Ctrl+V)"), grpRightClick);
        m_radRightClickPaste = new QRadioButton(
            tr("Right-click pastes clipboard directly (Shift+Right-click opens context menu)"), grpRightClick);

        bool directPaste = QWoSetting::rightClickDirectPaste();
        m_initRightClickDirectPaste = directPaste;
        m_radRightClickPaste->setChecked(directPaste);
        m_radRightClickMenu->setChecked(!directPaste);

        rcLay->addWidget(m_radRightClickMenu);
        rcLay->addWidget(m_radRightClickPaste);
        lay->addWidget(grpRightClick);

        QGroupBox *grpTuiMouse = new QGroupBox(tr("TUI App Mouse Mode (herdr / tmux / vim / htop)"), tabMouse);
        QVBoxLayout *tuiLay = new QVBoxLayout(grpTuiMouse);
        tuiLay->setSpacing(6);

        m_radTuiPasteMiddleMenu = new QRadioButton(
            tr("Right-click pastes directly; Middle-click (or Alt+Right-click) opens app menu (Recommended)"), grpTuiMouse);
        m_radTuiAppPassthrough = new QRadioButton(
            tr("Right-click opens app menu; Middle-click pastes directly"), grpTuiMouse);
        m_radTuiSinglePasteDoubleApp = new QRadioButton(
            tr("Single right-click pastes (~220ms); Double right-click opens app menu"), grpTuiMouse);

        QString tuiMode = QWoSetting::tuiMouseRightClickMode();
        m_initTuiMouseMode = tuiMode;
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

        QGroupBox *grpSelect = new QGroupBox(tr("Selection & Copy"), tabMouse);
        QVBoxLayout *selLay = new QVBoxLayout(grpSelect);
        selLay->setSpacing(8);

        m_chkAutoCopyOnSelect = new QCheckBox(
            tr("Auto-copy selected text to clipboard on mouse release"), grpSelect);
        m_initAutoCopyOnSelect = QWoSetting::autoCopyOnSelect();
        m_chkAutoCopyOnSelect->setChecked(m_initAutoCopyOnSelect);
        selLay->addWidget(m_chkAutoCopyOnSelect);
        lay->addWidget(grpSelect);

        QGroupBox *grpTabBar = new QGroupBox(tr("Tab Bar"), tabMouse);
        QHBoxLayout *tabBarLay = new QHBoxLayout(grpTabBar);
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
        m_initTabHoverDelayMs = QWoSetting::tabHoverSwitchDelayMs();
        m_spinTabHoverSec->setValue(m_initTabHoverDelayMs / 1000.0);

        QLabel *lblHoverHint = new QLabel(tr("(0 = Off)"), grpTabBar);
        tabBarLay->addWidget(lblHover);
        tabBarLay->addWidget(m_spinTabHoverSec);
        tabBarLay->addWidget(lblHoverHint);
        tabBarLay->addStretch(1);
        lay->addWidget(grpTabBar);

        QLabel *lblTip = new QLabel(
            tr("These mouse and copy/paste settings take effect immediately on all open terminals without restarting.\n"
               "In TUI mouse mode, hold Shift+Right-Click to open FOSTerm's menu or Shift+Drag to select text locally."),
            tabMouse);
        lblTip->setWordWrap(true);
        lay->addWidget(lblTip);
        lay->addStretch(1);

        tabs->addTab(tabMouse, tr("Mouse && Copy/Paste"));
    }

    // Tab 3: Customizable Shortcuts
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
            {"termPaste",      tr("Paste in Terminal:")},
            {"termCopy",       tr("Copy in Terminal:")},
            {"selectAll",      tr("Select All Session Content:")},
            {"copyAll",        tr("Copy All Session Content:")},
            {"nextTab",        tr("Next Tab (Right):")},
            {"prevTab",        tr("Previous Tab (Left):")},
            {"duplicateTab",   tr("Duplicate Current Tab:")},
            {"closeTab",       tr("Close Current Tab:")},
            {"sessionOptions", tr("Session Options:")},
            {"sessionManager", tr("Session Manager Tab:")},
            {"quickConnect",   tr("Quick Connect:")},
            {"newSession",     tr("New Session:")},
            {"localShell",     tr("Open Default Local Shell:")},
            {"logSession",     tr("Log Session (From Now):")},
            {"zoomIn",         tr("Zoom In Terminal:")},
            {"zoomOut",        tr("Zoom Out Terminal:")},
            {"zoomReset",      tr("Reset Terminal Zoom:")},
            {"fullScreen",     tr("Toggle Full Screen:")}
        };

        for(const ShortcutEntry &e : entries) {
            QHBoxLayout *row = new QHBoxLayout();
            row->setContentsMargins(0, 0, 0, 0);
            row->setSpacing(4);

            ShortcutCaptureEdit *edit = new ShortcutCaptureEdit(container);
            QKeySequence curSeq = QWoSetting::customShortcut(QString::fromLatin1(e.id));
            edit->setKeySequence(curSeq);
            edit->setMinimumWidth(190);
            m_initShortcuts.insert(QString::fromLatin1(e.id), curSeq);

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

    resize(600, 560);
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

QString QWoSystemOptionDialog::appliedOperationMode() const
{
    return m_appliedOperationMode;
}

QString QWoSystemOptionDialog::selectedOperationMode() const
{
    if(m_radModeWindTerm && m_radModeWindTerm->isChecked()) {
        return QStringLiteral("windterm");
    }
    if(m_radModeSecureCrt && m_radModeSecureCrt->isChecked()) {
        return QStringLiteral("securecrt");
    }
    return QStringLiteral("default");
}

void QWoSystemOptionDialog::updateOperationModeDescription(const QString &mode)
{
    if(m_lblModeDesc == nullptr) {
        return;
    }
    if(mode == QLatin1String("windterm")) {
        m_lblModeDesc->setText(
            tr("WindTerm Mode: Right-click pastes directly (TUI: right-paste / middle-menu), "
               "Ctrl+Shift+V paste (frees Ctrl+V for terminal/vim), Linux Backspace/Delete (0x7F / VT220), "
               "and unlocks flexible Left & Right sidebars (freely place Sessions / SFTP / Quick Connect on either side)."));
    }else if(mode == QLatin1String("securecrt")) {
        m_lblModeDesc->setText(
            tr("SecureCRT Mode: Right-click opens context menu (TUI: right-click app menu / middle-paste), "
               "Ctrl+V paste, Cisco/Legacy Backspace/Delete (^H / 0x7F), and auto-copy on select."));
    }else{
        m_lblModeDesc->setText(
            tr("FOSTerm Default: Right-click opens context menu (TUI: right-paste / middle-menu), "
               "Ctrl+V paste, Cisco/Legacy Backspace/Delete (^H / 0x7F), and auto-copy on select."));
    }
}

void QWoSystemOptionDialog::applyModePresetToUi(const QString &mode)
{
    updateOperationModeDescription(mode);
    if(mode == QLatin1String("windterm")) {
        if(m_radRightClickPaste) m_radRightClickPaste->setChecked(true);
        if(m_radTuiPasteMiddleMenu) m_radTuiPasteMiddleMenu->setChecked(true);
        if(m_chkAutoCopyOnSelect) m_chkAutoCopyOnSelect->setChecked(true);
    }else if(mode == QLatin1String("securecrt")) {
        if(m_radRightClickMenu) m_radRightClickMenu->setChecked(true);
        if(m_radTuiAppPassthrough) m_radTuiAppPassthrough->setChecked(true);
        if(m_chkAutoCopyOnSelect) m_chkAutoCopyOnSelect->setChecked(true);
    }else{
        if(m_radRightClickMenu) m_radRightClickMenu->setChecked(true);
        if(m_radTuiPasteMiddleMenu) m_radTuiPasteMiddleMenu->setChecked(true);
        if(m_chkAutoCopyOnSelect) m_chkAutoCopyOnSelect->setChecked(true);
    }
    for(auto it = m_shortcutEdits.constBegin(); it != m_shortcutEdits.constEnd(); ++it) {
        if(it.value()) {
            QString seq = QWoSetting::presetShortcut(mode, it.key());
            it.value()->setKeySequence(QKeySequence::fromString(seq, QKeySequence::PortableText));
        }
    }
}

void QWoSystemOptionDialog::restoreInitialUiSnapshot()
{
    updateOperationModeDescription(m_initialOperationMode);
    if(m_radRightClickPaste) m_radRightClickPaste->setChecked(m_initRightClickDirectPaste);
    if(m_radRightClickMenu) m_radRightClickMenu->setChecked(!m_initRightClickDirectPaste);
    if(m_initTuiMouseMode == QLatin1String("app_passthrough")) {
        if(m_radTuiAppPassthrough) m_radTuiAppPassthrough->setChecked(true);
    }else if(m_initTuiMouseMode == QLatin1String("single_paste_double_app")) {
        if(m_radTuiSinglePasteDoubleApp) m_radTuiSinglePasteDoubleApp->setChecked(true);
    }else{
        if(m_radTuiPasteMiddleMenu) m_radTuiPasteMiddleMenu->setChecked(true);
    }
    if(m_chkAutoCopyOnSelect) m_chkAutoCopyOnSelect->setChecked(m_initAutoCopyOnSelect);
    if(m_spinTabHoverSec) m_spinTabHoverSec->setValue(m_initTabHoverDelayMs / 1000.0);
    for(auto it = m_shortcutEdits.constBegin(); it != m_shortcutEdits.constEnd(); ++it) {
        if(it.value()) {
            it.value()->setKeySequence(m_initShortcuts.value(it.key()));
        }
    }
}

void QWoSystemOptionDialog::onOperationModeClicked()
{
    const QString mode = selectedOperationMode();
    if(mode == m_initialOperationMode) {
        m_modeChangedByUser = false;
        restoreInitialUiSnapshot();
    }else{
        m_modeChangedByUser = true;
        applyModePresetToUi(mode);
    }
}

void QWoSystemOptionDialog::onButtonSaveClicked()
{
    QString mode = selectedOperationMode();
    QWoSetting::setOperationMode(mode);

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
    if(m_spinTabHoverSec) {
        QWoSetting::setTabHoverSwitchDelayMs(qRound(m_spinTabHoverSec->value() * 1000.0));
    }
    for(auto it = m_shortcutEdits.constBegin(); it != m_shortcutEdits.constEnd(); ++it) {
        if(it.value()) {
            QWoSetting::setCustomShortcut(it.key(), it.value()->keySequence());
        }
    }
    if(m_modeChangedByUser) {
        QVariantMap ttyDef = QWoSetting::ttyDefault();
        if(mode == QLatin1String("windterm")) {
            ttyDef.insert(QStringLiteral("backspaceMode"), QStringLiteral("del"));
            ttyDef.insert(QStringLiteral("deleteMode"), QStringLiteral("vt220"));
        }else{
            ttyDef.insert(QStringLiteral("backspaceMode"), QStringLiteral("bs"));
            ttyDef.insert(QStringLiteral("deleteMode"), QStringLiteral("del"));
        }
        QWoSetting::setTtyDefault(ttyDef);
        m_appliedOperationMode = mode;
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
    QString mode = selectedOperationMode();
    for(auto it = m_shortcutEdits.constBegin(); it != m_shortcutEdits.constEnd(); ++it) {
        if(it.value()) {
            QString def = QWoSetting::presetShortcut(mode, it.key());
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
