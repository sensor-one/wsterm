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

#include "qwosessionttyproperty.h"
#include "ui_qwosessionttyproperty.h"
#include "qkxtermwidget.h"
#include "qkxtermitem.h"
#include "qwoutils.h"
#include "qkxutils.h"
#include "qwosetting.h"
#include "qkxkeytranslatormodel.h"
#include "qkxmessagebox.h"
#include "qwofontlistmodel.h"
#include "qkxpositionitem.h"
#include "qkxbuttonassist.h"
#include "qwosshconf.h"
#include "qkxcombinekeyactiondialog.h"

#include <QTabBar>
#include <QBoxLayout>
#include <QStringListModel>
#include <QTimer>
#include <QTextCodec>
#include <QFileDialog>
#include <QFontDatabase>
#include <QFile>
#include <QDebug>
#include <QPainter>
#include <QFontMetrics>
#include <QFontDialog>
#include <QSet>
#include <QPushButton>
#include <QMouseEvent>
#include <QToolButton>
#include <QDesktopServices>
#include <QInputDialog>
#include <QButtonGroup>
#include <QTreeWidget>
#include <QGroupBox>
#include <QFormLayout>
#include <QLabel>
#include <QCheckBox>

#define BUTTON_REMOVE_SIZE      (10)
#define BUTTON_MARGIN           (3)

QFontCleanDelegate::QFontCleanDelegate(QWidget *parent)
    : QStyledItemDelegate(parent)
{
    m_btnRemove = new QToolButton(parent);
    m_btnRemove->setIcon(QIcon("../private/skins/black/close.png"));
    m_btnRemove->setIconSize(QSize(BUTTON_REMOVE_SIZE,BUTTON_REMOVE_SIZE));
    QSize sz(BUTTON_REMOVE_SIZE,BUTTON_REMOVE_SIZE);
    m_btnRemove->resize(sz);
    m_btnRemove->hide();
}

bool QFontCleanDelegate::editorEvent(QEvent *ev, QAbstractItemModel *model, const QStyleOptionViewItem &option, const QModelIndex &idx)
{
    return _editorEvent(ev, model, option, idx);
}

void QFontCleanDelegate::paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &idx) const
{
    bool isCustom = idx.data(ROLE_CUSTOM_FONT).toBool();
    QStyledItemDelegate::paint(painter, option, idx);
    if(!isCustom) {
        return;
    }
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    QPalette pal = option.palette;
    painter->setBrush(Qt::NoBrush);
    QToolButton *btn = m_btnRemove;
    QStyleOptionButton button;
    button.state |= QStyle::State_Enabled;
    if(m_event == QEvent::MouseButtonPress) {
        button.state |= QStyle::State_Sunken;
        QString family = idx.data(Qt::DisplayRole).toString();
        emit removeArrived(family);
    }else if(m_event == QEvent::MouseButtonRelease) {
    }else if(m_event == QEvent::MouseMove) {
        button.state |= QStyle::State_MouseOver;
    }
    *((QEvent::Type*)&m_event) = QEvent::None;

    QRect rt = buttonRect(option.rect);

    button.rect = rt;
    button.text = btn->text();
    button.icon = btn->icon();
    button.iconSize = btn->iconSize();
    QApplication::style()->drawControl(QStyle::CE_PushButton, &button, painter, btn);
    painter->restore();
}

bool QFontCleanDelegate::_editorEvent(QEvent *ev, QAbstractItemModel *model, const QStyleOptionViewItem &option, const QModelIndex &idx)
{
    QMouseEvent *me = static_cast<QMouseEvent *> (ev);
    m_ptMouse = me->pos();
    QGuiApplication::restoreOverrideCursor();
    QRect rt = buttonRect(option.rect);
    QApplication::restoreOverrideCursor();
    if(!rt.contains(m_ptMouse)) {
        m_event = QEvent::None;
        return true;
    }
    QEvent::Type t = me->type();
    if(t == QEvent::MouseMove
            || t == QEvent::MouseButtonPress
            || t == QEvent::MouseButtonRelease) {
        m_event = t;
    }
    return true;
}

QRect QFontCleanDelegate::buttonRect(const QRect &itemRt) const
{
    QRect rt = m_btnRemove->rect();
    rt.adjust(-3, -3, 3, 3);
    rt.moveCenter(itemRt.center());
    rt.translate((itemRt.width() - rt.width()) / 2 - BUTTON_MARGIN, 0);
    return rt;
}

QWoSessionTTYProperty::QWoSessionTTYProperty(ETTYType type, QWidget *parent)
    : QDialog(parent)
    , ui(new Ui::QWoSessionTTYProperty)
    , m_bCustom(false)
    , m_ttyType(type)
{
    ui->setupUi(this);
    Qt::WindowFlags flags = windowFlags();
    setWindowFlags(flags &~Qt::WindowContextHelpButtonHint);
    setWindowTitle(tr("Session Options"));
    resize(880, 620);
    setMinimumSize(820, 560);

    initKeyboardPage();

    QVBoxLayout *layout = qobject_cast<QVBoxLayout*>(this->layout());
    layout->removeWidget(ui->stacked);

    QHBoxLayout *bodyLayout = new QHBoxLayout();
    bodyLayout->setSpacing(12);
    bodyLayout->setContentsMargins(0, 0, 0, 0);

    m_catTree = new QTreeWidget(this);
    m_catTree->setObjectName(QStringLiteral("sessionOptionsTree"));
    m_catTree->setHeaderLabel(tr("Category"));
    m_catTree->setFixedWidth(205);
    m_catTree->setRootIsDecorated(true);
    m_catTree->setIndentation(14);
    m_catTree->setExpandsOnDoubleClick(false);

    QTreeWidgetItem *termRoot = new QTreeWidgetItem(m_catTree, QStringList() << tr("Terminal"));
    QFont rootFt = termRoot->font(0);
    rootFt.setBold(true);
    termRoot->setFont(0, rootFt);
    termRoot->setData(0, Qt::UserRole, 0);

    auto addCat = [&](const QString &label, int pageIdx) -> QTreeWidgetItem* {
        QTreeWidgetItem *it = new QTreeWidgetItem(termRoot, QStringList() << label);
        it->setData(0, Qt::UserRole, pageIdx);
        return it;
    };
    QTreeWidgetItem *itemAppear = addCat(tr("Appearance"), 0);
    addCat(tr("Emulation & Keys"), 1);
    addCat(tr("Keytab / Shortcuts"), 2);
    addCat(tr("Advanced"), 3);
    addCat(tr("Background"), 4);
    termRoot->setExpanded(true);

    QObject::connect(m_catTree, SIGNAL(currentItemChanged(QTreeWidgetItem*,QTreeWidgetItem*)),
                     this, SLOT(onCategoryChanged(QTreeWidgetItem*,QTreeWidgetItem*)));

    bodyLayout->addWidget(m_catTree);
    bodyLayout->addWidget(ui->stacked, 1);
    layout->insertLayout(0, bodyLayout, 1);

    m_catTree->setCurrentItem(itemAppear);
    ui->stacked->setCurrentWidget(ui->pattern);

    m_preview = new QKxTermWidget(this);
    m_term = m_preview->termItem();
    m_term->setTermName("preview");
    m_term->showTermName(false);
    m_preview->setFixedHeight(135);
    ui->previewLayout->addWidget(m_preview);
    QTimer *timer = new QTimer(this);
    QObject::connect(timer, SIGNAL(timeout()), this, SLOT(onTimeout()));
    timer->start(1000);
    setFixPreviewString();

    QStringList schemas = m_term->availableColorSchemas();
    schemas.sort();
    ui->schema->setModel(new QStringListModel(schemas, this));
    QObject::connect(ui->schema, SIGNAL(currentIndexChanged(QString)),  this, SLOT(onColorCurrentIndexChanged(QString)));

    m_keysModel = new QKxKeyTranslatorModel(QWoSetting::privatePath(), ui->keymap->font(), this);
    ui->keymap->setModel(m_keysModel);
    ui->keymap->setIconSize(QSize(32, 32));

    QStringList kbly = QKxUtils::availableKeytabs();
    ui->keytab->setModel(new QStringListModel(kbly, this));
    QObject::connect(ui->keytab, SIGNAL(currentIndexChanged(QString)), this, SLOT(onKeytabCurrentIndexChanged(QString)));
    ui->keytab->setCurrentIndex(-1);
    ui->keytab->setCurrentText(DEFAULT_KEY_TRANSLATOR);

    // Align with SecureCRT: place Character Encoding directly on Appearance page below Font.
    ui->verticalLayout_6->removeWidget(ui->groupBox_2);
    ui->groupBox_2->setParent(ui->pattern);
    ui->groupBox_2->setTitle(tr("Character Encoding"));
    ui->groupBox_2->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    ui->verticalLayout->insertWidget(2, ui->groupBox_2);
    populateCharacterEncodings();
    ui->codepage->setEditable(false);
    QObject::connect(ui->codepage, SIGNAL(currentIndexChanged(int)), this, SLOT(onCodepageCurrentIndexChanged(int)));

    ui->fontSize->setRange(6, 48);
    ui->fontChooser->setEditable(false);
    m_delegate = new QFontCleanDelegate(ui->fontChooser);
    ui->fontChooser->setItemDelegate(m_delegate);
    QWoFontListModel *model = new QWoFontListModel(this);
    ui->fontChooser->setModel(model);

    QPushButton *btnFontDialog = new QPushButton(tr("Font..."), ui->groupBox_13);
    btnFontDialog->setToolTip(tr("Open system font chooser dialog"));
    ui->horizontalLayout_5->insertWidget(3, btnFontDialog);
    QObject::connect(btnFontDialog, SIGNAL(clicked()), this, SLOT(onFontDialogClicked()));

    QObject::connect(ui->keymap, SIGNAL(doubleClicked(QModelIndex)), this, SLOT(onKeymapItemDBClicked(QModelIndex)));
    QHeaderView *hdrView = ui->keymap->header();
    if(hdrView != nullptr) {
        hdrView->setStretchLastSection(true);
        hdrView->setSectionResizeMode(QHeaderView::ResizeToContents);
    }

    QObject::connect(m_delegate, SIGNAL(removeArrived(QString)), this, SLOT(onFontFamilyRemove(QString)));
    QObject::connect(ui->fontChooser, SIGNAL(currentIndexChanged(QString)), this, SLOT(onFontCurrentIndexChanged(QString)));
    QObject::connect(ui->fontSize, SIGNAL(valueChanged(int)), this, SLOT(onFontValueChanged(int)));
    QObject::connect(ui->blockCursor, SIGNAL(toggled(bool)), this, SLOT(onBlockCursorToggled()));
    QObject::connect(ui->underlineCursor, SIGNAL(toggled(bool)), this, SLOT(onUnderlineCursorToggled()));
    QObject::connect(ui->beamCursor, SIGNAL(toggled(bool)), this, SLOT(onBeamCursorToggled()));

    QObject::connect(ui->btnSave, SIGNAL(clicked()), this, SLOT(onButtonSaveClicked()));
    QObject::connect(ui->btnSaveToAll, SIGNAL(clicked()), this, SLOT(onButtonSaveToAllClicked()));
    QObject::connect(ui->btnCancel, SIGNAL(clicked()), this, SLOT(close()));

    const QList<QPushButton*> pushButtons = findChildren<QPushButton*>();
    for(QPushButton *b : pushButtons) {
        b->setAutoDefault(false);
        b->setDefault(false);
    }
    ui->btnSave->setAutoDefault(true);
    ui->btnSave->setDefault(true);

    {
        QObject::connect(ui->chkDragCopyPaste, &QRadioButton::clicked, this, [=](){
            if(ui->chkDragCopyPaste->isChecked()) {
                ui->chkDragToInput->setChecked(false);
            }
        });
        QObject::connect(ui->chkDragToInput, &QRadioButton::clicked, this, [=](){
            if(ui->chkDragToInput->isChecked()) {
                ui->chkDragCopyPaste->setChecked(false);
            }
        });
    }

    {
        m_chkRKeyDirectPaste = new QCheckBox(tr("Right click to paste clipboard (Shift+Right click for menu)."), ui->groupBox_3);
        ui->verticalLayout_5->insertWidget(3, m_chkRKeyDirectPaste);
        QObject::connect(m_chkRKeyDirectPaste, &QAbstractButton::clicked, this, [=](){
            if(m_chkRKeyDirectPaste->isChecked()) {
                ui->chkRKeyCopy->setChecked(false);
                ui->chkRKeyCopyPaste->setChecked(false);
            }
        });
        QObject::connect(ui->chkRKeyCopyPaste, &QAbstractButton::clicked, this, [=](){
            if(ui->chkRKeyCopyPaste->isChecked()) {
                ui->chkRKeyCopy->setChecked(false);
                m_chkRKeyDirectPaste->setChecked(false);
            }
        });
        QObject::connect(ui->chkRKeyCopy, &QAbstractButton::clicked, this, [=](){
            if(ui->chkRKeyCopy->isChecked()) {
                ui->chkRKeyCopyPaste->setChecked(false);
                m_chkRKeyDirectPaste->setChecked(false);
            }
        });
    }

    if(m_ttyType == ETTY_LocalShell) {
        ui->shellPathGroup->setVisible(true);
        ui->shellPath->setReadOnly(false);
        ui->shellPath->setPlaceholderText(tr("Executable path or command line (e.g. powershell.exe or wsl.exe -d Ubuntu)"));
        QObject::connect(ui->btnBrowser, SIGNAL(clicked()), this, SLOT(onShellPathButtonClicked()));
    }else{
        ui->shellPathGroup->setVisible(false);
    }

    {
        QFont ft = QFontDatabase::systemFont(QFontDatabase::FixedFont);
        ui->systemFont->setFont(ft);
        int pointSize = ft.pointSize();
        QString family = ft.family();
        QString label = tr("System recommended:") + QString(" %1, %2pt").arg(family).arg(pointSize);
        ui->systemFont->setText(label);
    }

    QObject::connect(ui->btnImport, SIGNAL(clicked()), this, SLOT(onButtonImportClicked()));

    {
        ui->frame->layout()->deleteLater();
        QVBoxLayout *layout = new QVBoxLayout(ui->frame);
        m_item = new QKxPositionItem(ui->frame);
        m_item->setFixedSize(100, 100);
        QObject::connect(m_item, SIGNAL(clicked(int)), ui->chkTileNone, SLOT(click()));
        layout->addWidget(m_item);
    }
    {
        int val = QWoSetting::terminalBackgroundImageAlpha();
        ui->bkImgAlpha->setRange(30, 220);
        ui->bkImgAlpha->setValue(val);
        ui->alphaValue->setText(QString::number(val));
    }
    {
        bool smooth = QWoSetting::terminalBackgroundImageEdgeSmooth();
        ui->chkEdgeSmooth->setChecked(smooth);
    }
    {
        QString path = QWoSetting::terminalBackgroundImage();
        ui->bkImage->setText(path);

        QKxButtonAssist *btn = new QKxButtonAssist("../private/skins/black/remove.png", ui->bkImage);
        QObject::connect(btn, SIGNAL(clicked(int)), ui->bkImage, SLOT(clear()));
    }

    {
        QString pos = QWoSetting::terminalBackgroundImagePosition();
        m_item->setPositionAsString(pos);
    }

    {
        QObject::connect(ui->btnClone, SIGNAL(clicked()), this, SLOT(onCloneButtonClicked()));
        QObject::connect(ui->btnReload, SIGNAL(clicked()), this, SLOT(onReloadButtonClicked()));
        QObject::connect(ui->btnRename, SIGNAL(clicked()), this, SLOT(onRenameButtonClicked()));
        QObject::connect(ui->btnRemove, SIGNAL(clicked()), this, SLOT(onDeleteButtonClicked()));
        QObject::connect(ui->btnWrite, SIGNAL(clicked()), this, SLOT(onWriteButtonClicked()));

        QObject::connect(ui->btnKeyAdd, SIGNAL(clicked()), this, SLOT(onKeyAddButtonClicked()));
        QObject::connect(ui->btnKeyCopy, SIGNAL(clicked()), this, SLOT(onKeyCopyButtonClicked()));
        QObject::connect(ui->btnKeyModify, SIGNAL(clicked()), this, SLOT(onKeyModifyButtonClicked()));
        QObject::connect(ui->btnKeyRemove, SIGNAL(clicked()), this, SLOT(onKeyRemoveButtonClicked()));
    }

    QObject::connect(ui->chkTileNone, SIGNAL(clicked()), this, SLOT(onTileButtonClicked()));
    QObject::connect(ui->chkTileH, SIGNAL(clicked()), this, SLOT(onTileButtonClicked()));
    QObject::connect(ui->chkTileV, SIGNAL(clicked()), this, SLOT(onTileButtonClicked()));
    QObject::connect(ui->chkTileAll, SIGNAL(clicked()), this, SLOT(onTileButtonClicked()));
    QObject::connect(ui->btnSelect, SIGNAL(clicked()), this, SLOT(onSelectButtonClicked()));

    QObject::connect(ui->bkImgAlpha, SIGNAL(valueChanged(int)), this, SLOT(onBkImageAlphaValueChanged(int)));

    QObject::connect(ui->btnKeyHelp, &QAbstractButton::clicked, this, [=](){
        const QString url = QWoSetting::isChineseLanguageFile()
            ? QStringLiteral("https://github.com/sensor-one/wsterm/blob/main/doc/README-zh_CN.md")
            : QStringLiteral("https://github.com/sensor-one/wsterm/blob/main/README.md");
        QDesktopServices::openUrl(QUrl(url));
    });
    initDefault();
}

void QWoSessionTTYProperty::initKeyboardPage()
{
    m_keyboardPage = new QWidget(ui->stacked);
    QVBoxLayout *pageLayout = new QVBoxLayout(m_keyboardPage);
    pageLayout->setContentsMargins(0, 0, 0, 0);
    pageLayout->setSpacing(12);

    if(m_ttyType != ETTY_SerialPort) {
        QGroupBox *grpTermType = new QGroupBox(tr("Terminal Type ($TERM)"), m_keyboardPage);
        QVBoxLayout *ttLayout = new QVBoxLayout(grpTermType);
        ttLayout->setSpacing(6);

        QFormLayout *ttForm = new QFormLayout();
        ttForm->setSpacing(10);
        ttForm->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);

        m_comboTermType = new QComboBox(grpTermType);
        m_comboTermType->setObjectName(QStringLiteral("termTypeCombo"));
        m_comboTermType->setEditable(false);
        m_comboTermType->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        m_comboTermType->addItem(m_ttyType == ETTY_Default ? tr("Protocol default") : tr("Inherit global setting"),
                                 QString());
        const QStringList presets = WoTerminalType::standardTypes();
        for(const QString &t : presets) {
            m_comboTermType->addItem(t, t);
        }
        ttForm->addRow(tr("Terminal type:"), m_comboTermType);
        ttLayout->addLayout(ttForm);

        QLabel *lblTermTypeHint = new QLabel(
            tr("Sent as $TERM during SSH, Telnet, RLogin, or Local Shell negotiation (reconnect required for active sessions). "
               "Use 'xterm-256color' for modern servers/TUI apps, 'vt100'/'xterm' for legacy devices, or 'dumb' for plain output without ANSI control codes."),
            grpTermType);
        lblTermTypeHint->setWordWrap(true);
        ttLayout->addWidget(lblTermTypeHint);

        pageLayout->addWidget(grpTermType);
    }

    QGroupBox *grpMapped = new QGroupBox(tr("Mapped Keys — Backspace && Delete (SecureCRT-style)"), m_keyboardPage);
    QVBoxLayout *grpLayout = new QVBoxLayout(grpMapped);
    grpLayout->setSpacing(10);

    QFormLayout *form = new QFormLayout();
    form->setSpacing(10);
    form->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);

    m_comboBackspace = new QComboBox(grpMapped);
    m_comboBackspace->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_comboBackspace->addItem(tr("Follow Keytab"), QStringLiteral("keytab"));
    m_comboBackspace->addItem(tr("ASCII DEL (^?, 0x7F) — Linux / XTerm"), QStringLiteral("del"));
    m_comboBackspace->addItem(tr("Ctrl+H (^H, 0x08) — Switches / Legacy"), QStringLiteral("bs"));
    m_comboBackspace->addItem(tr("VT220 Delete (\\x1b[3~)"), QStringLiteral("vt220"));
    form->addRow(tr("Backspace sends:"), m_comboBackspace);

    m_comboDelete = new QComboBox(grpMapped);
    m_comboDelete->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_comboDelete->addItem(tr("Follow Keytab"), QStringLiteral("keytab"));
    m_comboDelete->addItem(tr("VT220 (\\x1b[3~) — Linux / XTerm"), QStringLiteral("vt220"));
    m_comboDelete->addItem(tr("ASCII DEL (^?, 0x7F)"), QStringLiteral("del"));
    m_comboDelete->addItem(tr("Ctrl+H (^H, 0x08)"), QStringLiteral("bs"));
    form->addRow(tr("Delete sends:"), m_comboDelete);

    grpLayout->addLayout(form);

    // Quick presets row
    QHBoxLayout *presetRow = new QHBoxLayout();
    presetRow->setSpacing(8);
    QLabel *lblPreset = new QLabel(tr("Quick presets:"), grpMapped);
    presetRow->addWidget(lblPreset);

    QPushButton *btnLinux = new QPushButton(tr("Linux / XTerm"), grpMapped);
    btnLinux->setToolTip(tr("Backspace -> ASCII DEL (0x7F), Delete -> VT220 (\\x1b[3~)"));
    QObject::connect(btnLinux, &QPushButton::clicked, this, [=]() {
        setComboByData(m_comboBackspace, QStringLiteral("del"));
        setComboByData(m_comboDelete, QStringLiteral("vt220"));
    });
    presetRow->addWidget(btnLinux);

    QPushButton *btnNetwork = new QPushButton(tr("Cisco / Legacy"), grpMapped);
    btnNetwork->setToolTip(tr("Backspace -> Ctrl+H (0x08), Delete -> ASCII DEL (0x7F)"));
    QObject::connect(btnNetwork, &QPushButton::clicked, this, [=]() {
        setComboByData(m_comboBackspace, QStringLiteral("bs"));
        setComboByData(m_comboDelete, QStringLiteral("del"));
    });
    presetRow->addWidget(btnNetwork);

    QPushButton *btnReset = new QPushButton(tr("Follow Keytab"), grpMapped);
    btnReset->setToolTip(tr("Use mappings defined in the active Keytab file"));
    QObject::connect(btnReset, &QPushButton::clicked, this, [=]() {
        setComboByData(m_comboBackspace, QStringLiteral("keytab"));
        setComboByData(m_comboDelete, QStringLiteral("keytab"));
    });
    presetRow->addWidget(btnReset);
    presetRow->addStretch(1);
    grpLayout->addLayout(presetRow);

    m_lblMappedKeyHint = new QLabel(grpMapped);
    m_lblMappedKeyHint->setObjectName(QStringLiteral("mappedKeyHint"));
    m_lblMappedKeyHint->setWordWrap(true);
    grpLayout->addWidget(m_lblMappedKeyHint);

    pageLayout->addWidget(grpMapped);

    QGroupBox *grpTips = new QGroupBox(tr("Compatibility Notes"), m_keyboardPage);
    QVBoxLayout *tipsLayout = new QVBoxLayout(grpTips);
    QLabel *lblTips = new QLabel(
        tr("• If pressing Backspace prints '^?' or does not delete characters on network switches, routers, or legacy Unix hosts, set Backspace to 'ASCII BS / Ctrl+H (0x08)'.\n"
           "• If pressing Backspace prints '^H' on Linux/Ubuntu servers, set Backspace to 'ASCII DEL (0x7F)'.\n"
           "• If pressing Delete prints '~' or deletes backwards, switch Delete between 'VT220 (\\x1b[3~)' and 'ASCII DEL (0x7F)'.\n"
           "• Changes take effect immediately on the current session after clicking Save, without reconnecting."),
        grpTips);
    lblTips->setWordWrap(true);
    tipsLayout->addWidget(lblTips);
    pageLayout->addWidget(grpTips);

    pageLayout->addStretch(1);

    QObject::connect(m_comboBackspace, SIGNAL(currentIndexChanged(int)), this, SLOT(onMappedKeyOptionChanged()));
    QObject::connect(m_comboDelete, SIGNAL(currentIndexChanged(int)), this, SLOT(onMappedKeyOptionChanged()));

    ui->stacked->addWidget(m_keyboardPage);
    updateMappedKeyHint();
}

void QWoSessionTTYProperty::setSessionTitle(const QString &title)
{
    if(title.isEmpty()) {
        setWindowTitle(tr("Session Options"));
    }else{
        setWindowTitle(tr("Session Options — %1").arg(title));
    }
}

void QWoSessionTTYProperty::selectCategory(int pageIndex)
{
    if(!m_catTree || m_catTree->topLevelItemCount() == 0) {
        onPageCurrentChanged(pageIndex);
        return;
    }
    QTreeWidgetItem *root = m_catTree->topLevelItem(0);
    for(int i = 0; i < root->childCount(); ++i) {
        QTreeWidgetItem *ch = root->child(i);
        if(ch->data(0, Qt::UserRole).toInt() == pageIndex) {
            m_catTree->setCurrentItem(ch);
            return;
        }
    }
    onPageCurrentChanged(pageIndex);
}

void QWoSessionTTYProperty::onCategoryChanged(QTreeWidgetItem *current, QTreeWidgetItem *previous)
{
    Q_UNUSED(previous);
    if(current == nullptr) {
        return;
    }
    int idx = current->data(0, Qt::UserRole).toInt();
    onPageCurrentChanged(idx);
}

void QWoSessionTTYProperty::onMappedKeyOptionChanged()
{
    updateMappedKeyHint();
}

void QWoSessionTTYProperty::selectTerminalType(const QVariantMap &settings)
{
    if(!m_comboTermType) {
        return;
    }
    const QString type = WoTerminalType::sanitize(settings.value("termType").toString(), QString());
    int index = type.isEmpty() ? 0 : m_comboTermType->findData(type);
    if(index < 0) {
        m_comboTermType->addItem(type, type);
        index = m_comboTermType->count() - 1;
    }
    m_comboTermType->setCurrentIndex(index);
}

void QWoSessionTTYProperty::setComboByData(QComboBox *combo, const QString &val)
{
    if(combo == nullptr) {
        return;
    }
    int idx = combo->findData(val);
    combo->setCurrentIndex(idx >= 0 ? idx : 0);
}

void QWoSessionTTYProperty::updateMappedKeyHint()
{
    if(!m_lblMappedKeyHint || !m_comboBackspace || !m_comboDelete) {
        return;
    }
    auto descBs = [](const QString &k) -> QString {
        if(k == "del") return QStringLiteral("0x7F (^?)");
        if(k == "bs") return QStringLiteral("0x08 (^H)");
        if(k == "vt220") return QStringLiteral("\\x1b[3~");
        return tr("Keytab default");
    };
    auto descDel = [](const QString &k) -> QString {
        if(k == "vt220") return QStringLiteral("\\x1b[3~");
        if(k == "del") return QStringLiteral("0x7F (^?)");
        if(k == "bs") return QStringLiteral("0x08 (^H)");
        return tr("Keytab default");
    };
    QString bs = m_comboBackspace->currentData().toString();
    QString del = m_comboDelete->currentData().toString();
    m_lblMappedKeyHint->setText(
        tr("Active sequence:  Backspace -> %1    |    Delete -> %2")
        .arg(descBs(bs), descDel(del)));
}

QWoSessionTTYProperty::~QWoSessionTTYProperty()
{
    delete ui;
}

void QWoSessionTTYProperty::setCustom(const QVariantMap &_mdata)
{
    QVariantMap global = QWoSetting::ttyDefault();
    QVariantMap mdata = HostInfo::merge(global, _mdata);
    m_bCustom = true;

    {
        QString schema = mdata.value("colorSchema", DEFAULT_COLOR_SCHEMA).toString();
        ui->schema->setCurrentText(schema);
        m_term->setColorSchema(schema);
    }
    {
        QString name = mdata.value("keyTranslator", DEFAULT_KEY_TRANSLATOR).toString();
        ui->keytab->setCurrentText(name);
    }
    {
        QString name = mdata.value("textCodec", mdata.value("textcodec", DEFAULT_TEXT_CODEC)).toString();
        selectCodec(name);
        m_term->setTextCodec(selectedCodec());
    }
    {
        QFont ft = QFontDatabase::systemFont(QFontDatabase::FixedFont);
        QString fontName = mdata.value("fontName", ft.family()).toString();
        int fontSize = qBound(6, mdata.value("fontSize", ft.pointSize()).toInt(), 48);
        ui->fontSize->setValue(fontSize);
        ensureFontInChooser(fontName);
        ui->fontChooser->setCurrentText(fontName);
        m_term->setTerminalFont(fontName, fontSize);
        refleshFontPreview();
    }
    {
        QString cursorType = mdata.value("cursorType", "block").toString();
        if(cursorType.isEmpty() || cursorType == "block") {
            ui->blockCursor->setChecked(true);
        }else if(cursorType == "underline") {
            ui->underlineCursor->setChecked(true);
        }else {
            ui->beamCursor->setChecked(true);
        }
    }
    {
        QString line = mdata.value("historyLength", QString("%1").arg(DEFAULT_HISTORY_LINE_LENGTH)).toString();
        ui->lineSize->setText(line);
    }
    {
        bool checked = mdata.value("dragPaste", false).toBool();
        ui->chkDragCopyPaste->setChecked(checked);
    }
    {
        bool checked = mdata.value("dragInput", false).toBool();
        ui->chkDragToInput->setChecked(checked);
    }
    {
        bool hasOverride = mdata.value("sessionMouseOverride", false).toBool();
        bool checked = hasOverride ? mdata.value("selectCopy", QWoSetting::autoCopyOnSelect()).toBool() : QWoSetting::autoCopyOnSelect();
        ui->chkSelectToCopy->setChecked(checked);
        bool rkeyCopy = hasOverride ? mdata.value("rkeyCopy", false).toBool() : false;
        bool rkeyPaste = hasOverride ? mdata.value("rkeyPaste", false).toBool() : false;
        bool rkeyDirectPaste = hasOverride ? mdata.value("rkeyDirectPaste", false).toBool() : QWoSetting::rightClickDirectPaste();
        ui->chkRKeyCopy->setChecked(rkeyCopy);
        ui->chkRKeyCopyPaste->setChecked(rkeyPaste);
        if(m_chkRKeyDirectPaste) {
            m_chkRKeyDirectPaste->setChecked(rkeyDirectPaste);
        }
    }

    {
        QString path = mdata.value("shellPath").toString();
        ui->shellPath->setText(path);
    }

    {
        QString name = mdata.value("keyTranslator", DEFAULT_KEY_TRANSLATOR).toString();
        if(!m_keysModel->load(name)) {
            reloadKeytabsLater(name);
        }
    }
    // The merged map contains inherited values, not necessarily session overrides.
    selectTerminalType(_mdata);
    const QString defaultBs = (m_ttyType == ETTY_LocalShell) ? QStringLiteral("del") : QStringLiteral("bs");
    const QString defaultDel = (m_ttyType == ETTY_LocalShell) ? QStringLiteral("vt220") : QStringLiteral("del");
    setComboByData(m_comboBackspace, mdata.value("backspaceMode", defaultBs).toString());
    setComboByData(m_comboDelete, mdata.value("deleteMode", defaultDel).toString());
    updateMappedKeyHint();
}

QVariantMap QWoSessionTTYProperty::result() const
{
    return m_result;
}

void QWoSessionTTYProperty::onCloneButtonClicked()
{
    QString name = ui->keytab->currentText();
    QString path = QKxUtils::keytabPath(name);
    QFileInfo fi(path);
    if(!fi.exists()) {
        QKxMessageBox::information(this, tr("File information"), tr("File is not exist."));
        return;
    }
    int tryLeft = 3;
    QString fileName = name;
    QStringList keytabsAll = QKxUtils::availableKeytabs();
    while(tryLeft-- > 0) {
        fileName = QInputDialog::getText(this, tr("File name"), tr("Input a file name to save."), QLineEdit::Normal, fileName);
        if(fileName.isEmpty()) {
            return;
        }
        if(keytabsAll.contains(fileName)) {
            QKxMessageBox::information(this, tr("File information"), tr("A file with the same name already exists，Please input a new one."));
            continue;
        }
        QString pathCustom = QWoSetting::customKeytabPath();
        pathCustom = pathCustom+"/"+fileName;
        if(!fileName.endsWith(".keytab")) {
            pathCustom += ".keytab";
        }
        if(QFile::copy(path, pathCustom)) {
            reloadKeytabsLater(fileName);
            return;
        }
        QKxMessageBox::information(this, tr("File information"), tr("Failed to create file. Please check if the file name is a valid file name."));
    }
}

void QWoSessionTTYProperty::onReloadButtonClicked()
{
    reloadKeytabsLater();
}

void QWoSessionTTYProperty::onRenameButtonClicked()
{
    QString name = ui->keytab->currentText();
    if(isPrivateKeytab(name)) {
        QKxMessageBox::information(this, tr("Rename information"), tr("Internal private directory does not support this operation."));
        return;
    }
    QString path = QKxUtils::keytabPath(name);
    QFileInfo fi(path);
    QString fileName = QInputDialog::getText(this, tr("File information"), tr("Input a new file name"), QLineEdit::Normal, name);
    if(fileName.isEmpty()) {
        return;
    }
    QStringList all = QKxUtils::availableKeytabs();
    if(all.contains(fileName)) {
        QKxMessageBox::information(this, tr("Rename information"), tr("The name already exist, please input a new one."));
        return;
    }
    QString pathNew = fi.absolutePath();
    pathNew += "/" + fileName;
    if(!pathNew.endsWith(".keytab")) {
        pathNew += ".keytab";
    }
    if(!QFile::rename(fi.absoluteFilePath(), pathNew)) {
        QKxMessageBox::information(this, tr("Rename information"), tr("Failed to rename file")+":"+name);
        return;
    }
    reloadKeytabsLater(fileName);
}

void QWoSessionTTYProperty::onDeleteButtonClicked()
{
    QString name = ui->keytab->currentText();
    if(isPrivateKeytab(name)) {
        QKxMessageBox::information(this, tr("Delete information"), tr("Internal private directory does not support this operation."));
        return;
    }
    QString path = QKxUtils::keytabPath(name);
    if(QFile::remove(path)) {
        reloadKeytabsLater();
    }
}

void QWoSessionTTYProperty::onWriteButtonClicked()
{
    QString name = ui->keytab->currentText();
    if(isPrivateKeytab(name)) {
        QKxMessageBox::information(this, tr("Operation information"), tr("Modifying internal private files is not supported. Please clone a file before editing."));
        return;
    }
    m_keysModel->save(":/woterm/resource/keytab.template");
}

void QWoSessionTTYProperty::onKeyAddButtonClicked()
{
    if(!switchToModify()) {
        return;
    }
    QKxCombineKeyActionDialog dlg(this);
    QObject::connect(&dlg, &QKxCombineKeyActionDialog::messageArrived, this, [=](const QString& title, const QString& msg){
        QKxMessageBox::information(this, title, msg);
    });
    if(dlg.exec() == QDialog::Accepted+1) {
        QKxKeyTranslator::KeyInfo ki = dlg.result();
        QModelIndex idx = m_keysModel->add(ki);
        ui->keymap->setCurrentIndex(idx);
        ui->keymap->scrollTo(idx);
    }
}

void QWoSessionTTYProperty::onKeyCopyButtonClicked()
{
    if(!switchToModify()) {
        return;
    }

    QModelIndex idx = ui->keymap->currentIndex();
    if(!idx.isValid()) {
        QKxMessageBox::information(this, tr("Parameter error"), tr("No selection to modify"));
        return;
    }
    QKxKeyTranslator::KeyInfo ki;
    if(!m_keysModel->data(idx.row(), ki)) {
        QKxMessageBox::information(this, tr("Parameter error"), tr("No selection to modify"));
        return;
    }
    QModelIndex idx2 = m_keysModel->add(ki);
    ui->keymap->setCurrentIndex(idx2);
}

void QWoSessionTTYProperty::onKeyModifyButtonClicked()
{
    if(!switchToModify()) {
        return;
    }
    QModelIndex idx = ui->keymap->currentIndex();
    if(!idx.isValid()) {
        QKxMessageBox::information(this, tr("Parameter error"), tr("No selection to modify"));
        return;
    }
    onKeymapItemDBClicked(idx);
}

void QWoSessionTTYProperty::onKeyRemoveButtonClicked()
{
    if(!switchToModify()) {
        return;
    }
    QModelIndex idx = ui->keymap->currentIndex();
    if(!idx.isValid()) {
        QKxMessageBox::information(this, tr("Parameter error"), tr("No selection to modify"));
        return;
    }
    m_keysModel->remove(idx);
    if(idx.row() >= m_keysModel->count()) {
        idx = idx.siblingAtRow(idx.row()-1);
    }
    ui->keymap->setCurrentIndex(idx);
    ui->keymap->scrollTo(idx);
}

void QWoSessionTTYProperty::onKeymapItemDBClicked(const QModelIndex &idx)
{
    if(!switchToModify()) {
        return;
    }
    QKxCombineKeyActionDialog dlg(this);
    QObject::connect(&dlg, &QKxCombineKeyActionDialog::messageArrived, this, [=](const QString& title, const QString& msg){
        QKxMessageBox::information(this, title, msg);
    });
    QKxKeyTranslator::KeyInfo ki;
    if(!m_keysModel->data(idx.row(), ki)) {
        QKxMessageBox::information(this, tr("Parameter error"), tr("No selection to modify"));
        return;
    }
    dlg.init(ki);
    if(dlg.exec() == QDialog::Accepted+1) {
        QKxKeyTranslator::KeyInfo ki = dlg.result();
        QModelIndex idx2 = m_keysModel->modify(idx, ki);
        ui->keymap->setCurrentIndex(idx2);
        ui->keymap->scrollTo(idx2);
    }
}

void QWoSessionTTYProperty::onPageCurrentChanged(int idx)
{
    switch (idx) {
    case 0:
        ui->stacked->setCurrentWidget(ui->pattern);
        break;
    case 1:
        if(m_keyboardPage) {
            ui->stacked->setCurrentWidget(m_keyboardPage);
        }
        break;
    case 2:
        ui->stacked->setCurrentWidget(ui->shortcut);
        break;
    case 3:
        ui->stacked->setCurrentWidget(ui->other);
        break;
    case 4:
        ui->stacked->setCurrentWidget(ui->bkimg);
        break;
    }
}

void QWoSessionTTYProperty::onColorCurrentIndexChanged(const QString &txt)
{
    m_term->setColorSchema(txt);
}

void QWoSessionTTYProperty::onKeytabCurrentIndexChanged(const QString &txt)
{
    if(txt.isEmpty()) {
        return;
    }


    QString path = QDir::cleanPath(QKxUtils::keytabPath(txt));
    QString pathPrv = QDir::cleanPath(QWoSetting::privatePath());
    bool isPrv = path.startsWith(pathPrv);
    ui->btnRemove->setVisible(!isPrv);
    ui->btnRename->setVisible(!isPrv);
    ui->btnWrite->setVisible(!isPrv);

    //ui->btnKeyAdd->setEnabled(!isPrv);
    //ui->btnKeyCopy->setEnabled(!isPrv);
    //ui->btnKeyModify->setEnabled(!isPrv);
    //ui->btnKeyRemove->setEnabled(!isPrv);

    saveShortcut();
    if(!m_keysModel->load(txt)) {
        QKxMessageBox::information(this, tr("Shortcut information"), tr("Failed to load keytab file")+":"+txt);
        reloadKeytabsLater(DEFAULT_KEY_TRANSLATOR);
    }
}

void QWoSessionTTYProperty::onFontCurrentIndexChanged(const QString &family)
{
    QStringList styles = QKxUtils::familyStyles(family);
    refleshFontPreview();
}

void QWoSessionTTYProperty::onStyleCurrentIndexChanged(const QString &style)
{
    refleshFontPreview();
}

void QWoSessionTTYProperty::onFontValueChanged(int v)
{
    refleshFontPreview();
}

void QWoSessionTTYProperty::onFontDialogClicked()
{
    QString family = ui->fontChooser->currentText();
    int pt = ui->fontSize->value();
    QFont initialFont(family, pt);
    bool ok = false;
    QFont chosen = QFontDialog::getFont(&ok, initialFont, this, tr("Select Terminal Font"));
    if(!ok) {
        return;
    }
    QString newFamily = chosen.family();
    int newSize = qBound(6, chosen.pointSize() > 0 ? chosen.pointSize() : pt, 48);
    ensureFontInChooser(newFamily);
    ui->fontChooser->setCurrentText(newFamily);
    ui->fontSize->setValue(newSize);
    refleshFontPreview();
}

void QWoSessionTTYProperty::onCodepageCurrentIndexChanged(int idx)
{
    Q_UNUSED(idx);
    if(m_term) {
        m_term->setTextCodec(selectedCodec());
    }
}

void QWoSessionTTYProperty::populateCharacterEncodings()
{
    ui->codepage->clear();
    QTextCodec *loc = QTextCodec::codecForLocale();
    QString localeName = loc ? QString::fromLatin1(loc->name()) : QStringLiteral("System");

    struct CodecEntry {
        QString id;
        QString label;
    };
    const QList<CodecEntry> curated = {
        { QStringLiteral("UTF-8"),        QStringLiteral("UTF-8") },
        { QStringLiteral("ANSI"),         tr("ANSI / System Default (%1)").arg(localeName) },
        { QStringLiteral("GB18030"),      tr("GB18030 (Simplified Chinese)") },
        { QStringLiteral("GBK"),          tr("GBK (Simplified Chinese)") },
        { QStringLiteral("Big5"),         tr("Big5 (Traditional Chinese)") },
        { QStringLiteral("ISO-8859-1"),   tr("ISO-8859-1 (Western European / Latin-1)") },
        { QStringLiteral("Windows-1252"), tr("Windows-1252 (Western ANSI)") },
        { QStringLiteral("Shift-JIS"),    tr("Shift-JIS (Japanese)") },
        { QStringLiteral("EUC-JP"),       tr("EUC-JP (Japanese)") },
        { QStringLiteral("EUC-KR"),       tr("EUC-KR (Korean)") },
        { QStringLiteral("KOI8-R"),       tr("KOI8-R (Cyrillic)") },
        { QStringLiteral("Windows-1251"), tr("Windows-1251 (Cyrillic)") },
        { QStringLiteral("IBM850"),       tr("IBM850 (OEM Latin-1)") },
        { QStringLiteral("IBM437"),       tr("IBM437 (OEM US)") }
    };

    QSet<QString> seen;
    for(const CodecEntry &entry : curated) {
        ui->codepage->addItem(entry.label, entry.id);
        seen.insert(entry.id.toLower());
    }

    QStringList extras;
    const QList<QByteArray> all = QTextCodec::availableCodecs();
    for(const QByteArray &c : all) {
        QString name = QString::fromLatin1(c);
        QString lower = name.toLower();
        if(!seen.contains(lower)) {
            seen.insert(lower);
            extras.append(name);
        }
    }
    extras.sort(Qt::CaseInsensitive);
    if(!extras.isEmpty()) {
        ui->codepage->insertSeparator(ui->codepage->count());
        for(const QString &name : extras) {
            ui->codepage->addItem(name, name);
        }
    }
}

void QWoSessionTTYProperty::selectCodec(const QString &codec)
{
    QString key = codec.trimmed();
    if(key.isEmpty() || key.compare(QStringLiteral("UTF8"), Qt::CaseInsensitive) == 0) {
        key = QStringLiteral("UTF-8");
    }else if(key.compare(QStringLiteral("System"), Qt::CaseInsensitive) == 0
             || key.compare(QStringLiteral("Default"), Qt::CaseInsensitive) == 0) {
        key = QStringLiteral("ANSI");
    }
    for(int i = 0; i < ui->codepage->count(); ++i) {
        QString data = ui->codepage->itemData(i).toString();
        if(!data.isEmpty() && data.compare(key, Qt::CaseInsensitive) == 0) {
            ui->codepage->setCurrentIndex(i);
            return;
        }
    }
    ui->codepage->addItem(key, key);
    ui->codepage->setCurrentIndex(ui->codepage->count() - 1);
}

QString QWoSessionTTYProperty::selectedCodec() const
{
    QString data = ui->codepage->currentData().toString();
    if(!data.isEmpty()) {
        return data;
    }
    QString txt = ui->codepage->currentText().trimmed();
    return txt.isEmpty() ? QString::fromLatin1(DEFAULT_TEXT_CODEC) : txt;
}

void QWoSessionTTYProperty::ensureFontInChooser(const QString &family)
{
    if(family.trimmed().isEmpty()) {
        return;
    }
    if(ui->fontChooser->findText(family) >= 0) {
        return;
    }
    if(QWoFontListModel *model = qobject_cast<QWoFontListModel*>(ui->fontChooser->model())) {
        QStringList list = model->stringList();
        list.append(family);
        model->setStringList(list);
    }
}

void QWoSessionTTYProperty::onBkImageAlphaValueChanged(int v)
{
    ui->alphaValue->setText(QString::number(v));
}

void QWoSessionTTYProperty::onBlockCursorToggled()
{
    m_term->setCursorType(QKxTermItem::CT_Block);
}

void QWoSessionTTYProperty::onUnderlineCursorToggled()
{
    m_term->setCursorType(QKxTermItem::CT_Underline);
}

void QWoSessionTTYProperty::onBeamCursorToggled()
{
    m_term->setCursorType(QKxTermItem::CT_IBeam);
}

void QWoSessionTTYProperty::onTimeout()
{
    setFixPreviewString();
}

void QWoSessionTTYProperty::onButtonSaveClicked()
{
    m_result = save();
    if(m_result.isEmpty()) {
        return;
    }
    if(!m_bCustom && m_ttyType == ETTY_Default) {
        if(m_chkRKeyDirectPaste) {
            QWoSetting::setRightClickDirectPaste(m_chkRKeyDirectPaste->isChecked());
        }
        QWoSetting::setAutoCopyOnSelect(ui->chkSelectToCopy->isChecked());
        QWoSetting::setTtyDefault(m_result);
    }
    done(QDialog::Accepted);
}

void QWoSessionTTYProperty::onButtonSaveToAllClicked()
{
    m_result = save();
    if(m_result.isEmpty()) {
        return;
    }
    if(m_chkRKeyDirectPaste) {
        QWoSetting::setRightClickDirectPaste(m_chkRKeyDirectPaste->isChecked());
    }
    QWoSetting::setAutoCopyOnSelect(ui->chkSelectToCopy->isChecked());
    const bool preserveType = !m_comboTermType;
    // Inherit on a session means keep the global value. Protocol default in the
    // global dialog explicitly clears it. Serial dialogs never edit TERM.
    if(m_ttyType != ETTY_Default && !m_result.contains("termType")) {
        const QVariantMap defaults = QWoSetting::ttyDefault();
        if(defaults.contains("termType")) {
            m_result.insert("termType", defaults.value("termType"));
        }
    }
    QWoSetting::setTtyDefault(m_result);
    QWoSshConf::instance()->removeProperties(SshWithSftp, preserveType);
    if(!preserveType) {
        QVariantMap local = QWoSetting::localShell();
        if(local.remove("termType")) {
            QWoSetting::setLocalShell(local);
        }
    }
    m_result = QVariantMap();
    done(QDialog::Accepted+1);
}

void QWoSessionTTYProperty::onShellPathButtonClicked()
{
#ifdef Q_OS_WIN
    QString sufix = tr("Program Files (*.exe)");
#else
    QString sufix;
#endif
    QString path = ui->shellPath->text();
    QString fileName = QFileDialog::getOpenFileName(this, tr("Program Files"), path, sufix);
    if(!fileName.isEmpty()) {
        fileName = QDir::toNativeSeparators(fileName);
        ui->shellPath->setText(fileName);
    }
}

void QWoSessionTTYProperty::onButtonImportClicked()
{
    QString pathLast = QWoSetting::value("fontImport/lastPath", QDir::homePath()).toString();
    QStringList fileNames = QFileDialog::getOpenFileNames(this, tr("Font file"), pathLast);
    if(fileNames.isEmpty()) {
        return;
    }
    QFileInfo fi(fileNames.first());
    pathLast = fi.absolutePath();
    QWoSetting::setValue("fontImport/lastPath", pathLast);
    QWoFontListModel *model = qobject_cast<QWoFontListModel*>(ui->fontChooser->model());
    QStringList all = model->stringList();
    for(int i = 0; i < fileNames.length(); i++) {
        QString fileName = fileNames.at(i);
        importFont(all, fileName);
    }
    model->reload();
    QStringList families = model->stringList();
    QString txtSel = ui->fontChooser->currentText();
    if(families.contains(txtSel)) {
        ui->fontChooser->setCurrentText(txtSel);
    }else{
        ui->fontChooser->setCurrentIndex(0);
    }
}

void QWoSessionTTYProperty::onFontFamilyRemove(const QString &family)
{
    QStringList fileErrs;
    QKxUtils::removeCustomFontFamily(family, fileErrs);

    QWoFontListModel *model = qobject_cast<QWoFontListModel*>(ui->fontChooser->model());
    QMetaObject::invokeMethod(model, "reload", Qt::QueuedConnection);
}

void QWoSessionTTYProperty::onTileButtonClicked()
{
    QRadioButton *btn = qobject_cast<QRadioButton*>(sender());
    if(ui->chkTileNone == btn) {
        m_item->setTileMode(0);
    }else if(ui->chkTileH == btn){
        m_item->setTileMode(1);
    }else if(ui->chkTileV == btn) {
        m_item->setTileMode(2);
    }else if(ui->chkTileAll == btn) {
        m_item->setTileMode(3);
    }
}

void QWoSessionTTYProperty::onSelectButtonClicked()
{
    QString file = QFileDialog::getOpenFileName(this, tr("Image file"), QDir::homePath(), "Images (*.png *.jpg)");
    if(file.isEmpty()) {
        return;
    }
    QImage img(file);
    if(img.isNull() || img.width() < 128 || img.height() < 128) {
        QKxMessageBox::information(this, tr("Image information"), tr("Image size cannot be smaller than 128*128"));
        return;
    }

    ui->bkImage->setText(file);
}

void QWoSessionTTYProperty::saveShortcut(bool force)
{
    if(m_keysModel->hasModified()) {
        if(force) {
            m_keysModel->save(":/woterm/resource/keytab.template");
            return;
        }
        int code = QKxMessageBox::information(this, tr("Modify information"), tr("The shortcut file[%1] has been modified, do you need to save it?").arg(m_keysModel->name()), QMessageBox::Yes|QMessageBox::No);
        if(code == QMessageBox::Yes) {
            m_keysModel->save(":/woterm/resource/keytab.template");
        }
    }
}

QVariantMap QWoSessionTTYProperty::save()
{
    QVariantMap mvar;

    saveShortcut();

    QString schema = ui->schema->currentText();
    QString keytab = ui->keytab->currentText();
    QString textcodec = selectedCodec();
    QString fontName = ui->fontChooser->currentText();
    int fontSize = ui->fontSize->value();
    QString cursorType = ui->blockCursor->isChecked() ? "block" : (ui->beamCursor->isChecked() ? "beam": "underline");
    QString lineSize = ui->lineSize->text();
    mvar.insert("colorSchema", schema);
    mvar.insert("keyTranslator", keytab);
    mvar.insert("textCodec", textcodec);
    mvar.insert("textcodec", textcodec);
    mvar.insert("fontName", fontName);
    mvar.insert("fontSize", fontSize);
    mvar.insert("cursorType", cursorType);
    mvar.insert("historyLength", lineSize);
    const bool rkeyCopy = ui->chkRKeyCopy->isChecked();
    const bool rkeyPaste = ui->chkRKeyCopyPaste->isChecked();
    const bool rkeyDirectPaste = m_chkRKeyDirectPaste ? m_chkRKeyDirectPaste->isChecked() : false;
    const bool selectCopy = ui->chkSelectToCopy->isChecked();
    const bool differsFromGlobalMouse =
        rkeyCopy || rkeyPaste
        || (rkeyDirectPaste != QWoSetting::rightClickDirectPaste())
        || (selectCopy != QWoSetting::autoCopyOnSelect());
    if(m_bCustom && differsFromGlobalMouse) {
        mvar.insert("rkeyCopy", rkeyCopy);
        mvar.insert("rkeyPaste", rkeyPaste);
        mvar.insert("rkeyDirectPaste", rkeyDirectPaste);
        mvar.insert("selectCopy", selectCopy);
        mvar.insert("sessionMouseOverride", true);
    }
    mvar.insert("dragPaste", ui->chkDragCopyPaste->isChecked());
    mvar.insert("dragInput", ui->chkDragToInput->isChecked());
    if(m_comboTermType && m_comboTermType->currentIndex() > 0) {
        mvar.insert("termType", m_comboTermType->currentData().toString());
    }
    if(m_comboBackspace) {
        mvar.insert("backspaceMode", m_comboBackspace->currentData().toString());
    }
    if(m_comboDelete) {
        mvar.insert("deleteMode", m_comboDelete->currentData().toString());
    }

    if(m_ttyType == ETTY_LocalShell) {
        mvar.insert("shellPath", ui->shellPath->text());
    }

    /*set background image*/
    QString path = ui->bkImage->text();
    QWoSetting::setTerminalBackgroundImage(path);
    QWoSetting::setTerminalBackgroundImageAlpha(ui->bkImgAlpha->value());
    QWoSetting::setTerminalBackgroundImageEdgeSmooth(ui->chkEdgeSmooth->isChecked());
    QWoSetting::setTerminalBackgroundImagePosition(m_item->postionAsString());

    return mvar;
}

void QWoSessionTTYProperty::initDefault()
{
    QVariantMap mdata = QWoSetting::ttyDefault();

    QString schema = mdata.value("colorSchema", DEFAULT_COLOR_SCHEMA).toString();
    ui->schema->setCurrentText(schema);
    m_term->setColorSchema(schema);

    QString keytab = mdata.value("keyTranslator", DEFAULT_KEY_TRANSLATOR).toString();
    ui->keytab->setCurrentText(keytab);
    m_term->setKeyTranslatorByName(keytab);

    QString codec = mdata.value("textCodec", mdata.value("textcodec", DEFAULT_TEXT_CODEC)).toString();
    selectCodec(codec);
    m_term->setTextCodec(selectedCodec());

    QFont ft = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    QString fontName = mdata.value("fontName", ft.family()).toString();
    ensureFontInChooser(fontName);
    ui->fontChooser->setCurrentText(fontName);
    int fontSize = qBound(6, mdata.value("fontSize", ft.pointSize()).toInt(), 48);
    ui->fontSize->setValue(fontSize);
    m_term->setTerminalFont(fontName, fontSize);
    refleshFontPreview();

    QString cursorType = mdata.value("cursorType", "block").toString();
    if(cursorType == "block") {
        ui->blockCursor->setChecked(true);
    }else if(cursorType == "underline") {
        ui->underlineCursor->setChecked(true);
    }else {
        ui->beamCursor->setChecked(true);
    }
    QString line = mdata.value("historyLength", QString("%1").arg(DEFAULT_HISTORY_LINE_LENGTH)).toString();
    ui->lineSize->setText(line);
    {
        bool checked = mdata.value("dragPaste", false).toBool();
        ui->chkDragCopyPaste->setChecked(checked);
    }
    {
        bool checked = mdata.value("dragInput", false).toBool();
        ui->chkDragToInput->setChecked(checked);
    }    
    {
        bool hasOverride = mdata.value("sessionMouseOverride", false).toBool();
        bool rkeyCopy = hasOverride ? mdata.value("rkeyCopy", false).toBool() : false;
        bool rkeyPaste = hasOverride ? mdata.value("rkeyPaste", false).toBool() : false;
        bool rkeyDirectPaste = hasOverride ? mdata.value("rkeyDirectPaste", false).toBool() : QWoSetting::rightClickDirectPaste();
        ui->chkRKeyCopy->setChecked(rkeyCopy);
        ui->chkRKeyCopyPaste->setChecked(rkeyPaste);
        if(m_chkRKeyDirectPaste) {
            m_chkRKeyDirectPaste->setChecked(rkeyDirectPaste);
        }
        bool checked = hasOverride ? mdata.value("selectCopy", QWoSetting::autoCopyOnSelect()).toBool() : QWoSetting::autoCopyOnSelect();
        ui->chkSelectToCopy->setChecked(checked);
    }

    if(m_ttyType == ETTY_LocalShell){
        QString shellPath = mdata.value("shellPath", QWoUtils::findShellPath()).toString();
        ui->shellPath->setText(shellPath);
    }

    {
        QString name = mdata.value("keyTranslator", DEFAULT_KEY_TRANSLATOR).toString();
        if(!m_keysModel->load(name)) {
            reloadKeytabsLater(name);
        }
    }
    selectTerminalType(m_ttyType == ETTY_Default ? mdata : QVariantMap());
    const QString defaultBs = (m_ttyType == ETTY_LocalShell) ? QStringLiteral("del") : QStringLiteral("bs");
    const QString defaultDel = (m_ttyType == ETTY_LocalShell) ? QStringLiteral("vt220") : QStringLiteral("del");
    setComboByData(m_comboBackspace, mdata.value("backspaceMode", defaultBs).toString());
    setComboByData(m_comboDelete, mdata.value("deleteMode", defaultDel).toString());
    updateMappedKeyHint();
}

void QWoSessionTTYProperty::setFixPreviewString()
{
    m_term->clearAll();
    m_term->parseTest();
    m_term->parse(QStringLiteral("\r\n\033[0m\033[36m中文预览: 终端字体与字符集测试  0123456789  Il1 O0\033[0m").toUtf8());
}

void QWoSessionTTYProperty::refleshFontPreview()
{
    QString family = ui->fontChooser->currentText();
    int pt = ui->fontSize->value();
    int pointSize = QKxUtils::suggestFontSize(family, pt);
    QFontInfo fi = m_term->setTerminalFont(family, pointSize);
    if(family != fi.family() || pt != pointSize) {
        QString txt = QString("%1: %2(%3,%4),%5(%6,%7)").arg(tr("Input does not match actual")).arg(tr("input")).arg(family).arg(pt).arg(tr("output")).arg(fi.family()).arg(fi.pointSize());
        qDebug() << txt;
        ui->fontInfo->setVisible(true);
        ui->fontInfo->setText(txt);
    }else{
        ui->fontInfo->setVisible(false);
    }
}

bool QWoSessionTTYProperty::isPrivateKeytab(const QString &name)
{
    QString path = QDir::cleanPath(QKxUtils::keytabPath(name));
    QString pathPrv = QDir::cleanPath(QWoSetting::privatePath());
    return path.startsWith(pathPrv);
}

bool QWoSessionTTYProperty::importFont(const QStringList& allFamilies, const QString &fileName)
{
    QFileInfo fi(fileName);
    int fid = QFontDatabase::addApplicationFont(fileName);
    if(fid < 0) {
        QKxMessageBox::warning(this, tr("Import errors"), tr("The font format is not supported.")+QString("[%1]").arg(fileName));
        return false;
    }
    QStringList families = QFontDatabase::applicationFontFamilies(fid);
    QFontDatabase fdb;
    for(auto it = families.begin(); it != families.end(); ) {
        QString name = *it;
        if(allFamilies.contains(name)) {
            it = families.erase(it);
            continue;
        }
        if(!fdb.isSmoothlyScalable(name)) {
            it = families.erase(it);
            continue;
        }
        if(!fdb.isFixedPitch(name)) {
            it = families.erase(it);
        }else{
            it++;
        }
    }
    QFontDatabase::removeApplicationFont(fid);
    if(families.isEmpty()) {
        QKxMessageBox::warning(this, tr("Import errors"), tr("The font to be imported does not meet the requirements for terminal use.")+QString("[%1]").arg(fileName));
        return false;
    }
    QFile f(fileName);
    if(!f.open(QFile::ReadOnly)) {
        QKxMessageBox::warning(this, tr("Import errors"), tr("Failed to open the font file.")+QString("[%1,%2]").arg(fileName).arg(f.errorString()));
        return false;
    }
    QString path = QWoSetting::customFontPath();
    QString fileNew = path + "/" + fi.fileName();
    if(!f.copy(fileNew)) {
        QKxMessageBox::warning(this, tr("Import errors"), tr("Failed to backup the font file.")+QString("[%1,%2]").arg(fileName).arg(f.errorString()));
        return false;
    }
    return true;
}

void QWoSessionTTYProperty::reloadKeytabsLater(const QString& name)
{
    QString nameNow = ui->keytab->currentText();
    QKxUtils::cleanupKeytabs();
    QStringList all = QKxUtils::availableKeytabs();
    QStringListModel *model = qobject_cast<QStringListModel*>(ui->keytab->model());
    model->setStringList(all);

    QString target = name;
    if(name.isEmpty() || !all.contains(name)) {
        target = nameNow;
    }
    if(target.isEmpty() || !all.contains(target)) {
        target = DEFAULT_KEY_TRANSLATOR;
    }
    ui->keytab->setCurrentText(target);
}

bool QWoSessionTTYProperty::switchToModify()
{
    QString name = ui->keytab->currentText();
    if(isPrivateKeytab(name)) {
        QStringList keytabsAll = QKxUtils::availableKeytabs();
        for(int i = 0; i < 3; i++) {
            QStringList tips;
            tips.append(tr("The current profile does not support modification, a new profile will be created."));
            tips.append(tr("Please input a profile name."));
            QString fileName = QInputDialog::getText(this, tr("File name"), tips.join("\r\n"), QLineEdit::Normal, name);
            if(fileName.isEmpty()) {
                return false;
            }
            if(keytabsAll.contains(fileName)) {
                if(isPrivateKeytab(fileName)) {
                    QKxMessageBox::information(this, tr("File information"), tr("Modifying internal private files is not supported. Please input a new one."));
                    continue;
                }
                if(QKxMessageBox::information(this, tr("File information"), tr("Found a profile with the same name. Do you want to switch to that profile?"), QMessageBox::Yes|QMessageBox::No) != QMessageBox::Yes) {
                    return false;
                }
                ui->keytab->setCurrentText(fileName);
                reloadKeytabsLater(fileName);
                return true;
            }else{
                QString pathCustom = QWoSetting::customKeytabPath();
                pathCustom = pathCustom+"/"+fileName;
                if(!fileName.endsWith(".keytab")) {
                    pathCustom += ".keytab";
                }
                QString path = QDir::cleanPath(QKxUtils::keytabPath(name));
                if(!QFile::copy(path, pathCustom)) {
                    return false;
                }
                reloadKeytabsLater(fileName);
                return true;
            }
        }
    }
    return true;
}
