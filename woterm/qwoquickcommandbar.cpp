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

#include "qwoquickcommandbar.h"
#include "qwocrtbuttonbarparser.h"
#include "qwosetting.h"
#include "qwoshowerwidget.h"
#include "qwosshconf.h"
#include "qwotermwidget.h"
#include "qkxmessagebox.h"

#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QFormLayout>
#include <QScrollArea>
#include <QComboBox>
#include <QToolButton>
#include <QPushButton>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QCheckBox>
#include <QLabel>
#include <QDialog>
#include <QDialogButtonBox>
#include <QTreeWidget>
#include <QHeaderView>
#include <QMenu>
#include <QColorDialog>
#include <QUuid>
#include <QFrame>
#include <QScrollBar>
#include <QDoubleSpinBox>
#include <QSpinBox>
#include <QInputDialog>
#include <QRegularExpression>
#include <QTextCursor>
#include <QTextBlock>
#include <QFileDialog>
#include <QFileInfo>
#include <QRadioButton>
#include <QGroupBox>
#include <QSet>
#include <QTimer>
#include <QWheelEvent>
#include <QResizeEvent>
#include <QShowEvent>
#include <QGuiApplication>
#include <QScreen>
#include <QDateTime>

static const char *kQuickCmdInitializedKey    = "quickCommandBar/initialized";
static const char *kQuickCmdItemsKey          = "quickCommandBar/items";
static const char *kQuickCmdGroupKey          = "quickCommandBar/group";
static const char *kQuickCmdSessionGroupsKey  = "quickCommandBar/sessionGroups";

QVariantMap QuickCommandItem::toVariantMap() const
{
    QVariantMap m;
    m.insert("id", id);
    m.insert("label", label);
    m.insert("command", command);
    m.insert("group", group.isEmpty() ? QStringLiteral("Default") : group);
    m.insert("color", color);
    m.insert("appendEnter", appendEnter);
    m.insert("sendToAllPanes", sendToAllPanes);
    m.insert("parseEscapes", parseEscapes);
    m.insert("crtEscapes", crtEscapes);
    return m;
}

QuickCommandItem QuickCommandItem::fromVariantMap(const QVariantMap &m)
{
    QuickCommandItem it;
    it.id = m.value("id").toString();
    if(it.id.isEmpty()) {
        it.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    }
    it.label = m.value("label").toString();
    it.command = m.value("command").toString();
    it.group = m.value("group", QStringLiteral("Default")).toString().trimmed();
    if(it.group.isEmpty()) {
        it.group = QStringLiteral("Default");
    }
    it.color = m.value("color").toString();
    it.appendEnter = m.value("appendEnter", true).toBool();
    it.sendToAllPanes = m.value("sendToAllPanes", false).toBool();
    it.parseEscapes = m.value("parseEscapes", true).toBool();
    it.crtEscapes = m.value("crtEscapes", false).toBool();
    return it;
}

QByteArray QWoQuickCommandBar::buildPayload(const QuickCommandItem &item)
{
    QByteArray combined;
    const QList<QuickCommandStep> steps = buildSteps(item);
    for(const QuickCommandStep &step : steps) {
        combined.append(step.payload);
    }
    return combined;
}

QList<QuickCommandStep> QWoQuickCommandBar::buildSteps(const QuickCommandItem &item)
{
    QList<QuickCommandStep> steps;
    const QList<CrtButtonBarParser::ParsedCommandStep> parsed =
        CrtButtonBarParser::buildCommandSteps(item.command, item.appendEnter, item.parseEscapes, item.crtEscapes);
    steps.reserve(parsed.size());
    for(const CrtButtonBarParser::ParsedCommandStep &st : parsed) {
        steps.append(QuickCommandStep(st.delayMs, st.payload));
    }
    return steps;
}

bool QWoQuickCommandBar::hasDelayedSteps(const QuickCommandItem &item)
{
    QList<QuickCommandStep> steps = buildSteps(item);
    for(int i = 0; i < steps.size(); ++i) {
        if(steps.at(i).delayMs > 0) {
            return true;
        }
    }
    return false;
}

int QWoQuickCommandBar::resolveButtonWidth(int textWidth, int padWidth, int configuredWidth, bool fixedWidth)
{
    const int autoW = qMax(22, textWidth + padWidth);
    if(configuredWidth <= 0) {
        return autoW;
    }
    const int targetW = qBound(24, configuredWidth, 300);
    return fixedWidth ? targetW : qMax(targetW, autoW);
}

QWoQuickCommandBar::QWoQuickCommandBar(QWidget *parent)
    : QWidget(parent)
    , m_defaultGroup(QStringLiteral("All"))
    , m_currentGroup(QStringLiteral("All"))
    , m_activeSessionPersistent(false)
    , m_lastOverflowHideMs(0)
{
    setObjectName("quickCommandBar");
    setFixedHeight(32);
    buildUi();
    reload();

    auto *conf = QWoSshConf::instance();
    connect(conf, &QWoSshConf::serverRenamed, this, [this](const QString &from, const QString &to) {
        migrateSessionGroup(QStringLiteral("session:") + from, true, QStringLiteral("session:") + to, true);
    });
    connect(conf, &QWoSshConf::tempHostPromoted, this, [this](const QString &from, const QString &to, bool keep) {
        migrateSessionGroup(QStringLiteral("temp:") + from, false, QStringLiteral("session:") + to, true, keep);
    });
    connect(conf, &QWoSshConf::serverRemove, this, [this](const QString &name) {
        removeSessionGroup(QStringLiteral("session:") + name, true);
    });
    connect(conf, &QWoSshConf::tempHostRemoved, this, [this](const QString &name) {
        removeSessionGroup(QStringLiteral("temp:") + name, false);
    });
}

QWoQuickCommandBar::~QWoQuickCommandBar()
{
}

QList<QuickCommandItem> QWoQuickCommandBar::items() const
{
    return m_items;
}

void QWoQuickCommandBar::reload()
{
    loadFromSettings();
    refreshGroups();
    rebuildButtons();
}

void QWoQuickCommandBar::buildUi()
{
    QHBoxLayout *root = new QHBoxLayout(this);
    root->setContentsMargins(4, 2, 4, 2);
    root->setSpacing(3);

    m_comboGroup = new QComboBox(this);
    m_comboGroup->setObjectName("quickCmdGroupCombo");
    m_comboGroup->setMinimumWidth(88);
    m_comboGroup->setMaximumWidth(150);
    m_comboGroup->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    m_comboGroup->setToolTip(tr("Filter Quick Command Group"));
    root->addWidget(m_comboGroup);
    QObject::connect(m_comboGroup, SIGNAL(currentIndexChanged(int)), this, SLOT(onGroupChanged(int)));

    m_scrollArea = new QScrollArea(this);
    m_scrollArea->setObjectName("quickCmdScroll");
    m_scrollArea->setFrameShape(QFrame::NoFrame);
    m_scrollArea->setWidgetResizable(true);
    m_scrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_scrollArea->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_scrollArea->setFixedHeight(26);
    m_scrollArea->viewport()->installEventFilter(this);
    QObject::connect(m_scrollArea->horizontalScrollBar(), &QScrollBar::valueChanged, this, [this]() {
        updateOverflowButton();
    });

    m_btnContainer = new QWidget(m_scrollArea);
    m_btnContainer->setObjectName("quickCmdContainer");
    m_btnLayout = new QHBoxLayout(m_btnContainer);
    m_btnLayout->setContentsMargins(0, 0, 0, 0);
    m_btnLayout->setSpacing(3);
    m_btnLayout->addStretch(1);
    m_scrollArea->setWidget(m_btnContainer);
    root->addWidget(m_scrollArea, 1);

    // Compact scroll left / right or direct add / manage / close buttons
    auto makeIconBtn = [&](const QString& iconPath, const QString& tip, const QString& objName) -> QToolButton* {
        QToolButton *b = new QToolButton(this);
        b->setObjectName(objName);
        b->setIcon(QIcon(iconPath));
        b->setIconSize(QSize(14, 14));
        b->setToolTip(tip);
        b->setFixedSize(26, 26);
        return b;
    };

    m_btnOverflow = new QToolButton(this);
    m_btnOverflow->setObjectName("quickCmdOverflowBtn");
    m_btnOverflow->setText(QString::fromUtf8("\xC2\xBB"));
    m_btnOverflow->setToolTip(tr("Show hidden quick commands"));
    m_btnOverflow->setFixedSize(26, 25);
    m_btnOverflow->setVisible(false);

    m_btnAdd = makeIconBtn("../private/skins/black/add2.png", tr("Add Custom Quick Command"), "quickCmdActionBtn");
    m_btnManage = makeIconBtn("../private/skins/black/setting.png", tr("Manage Quick Commands"), "quickCmdActionBtn");
    m_btnClose = makeIconBtn("../private/skins/black/tabclose.png", tr("Hide Quick Command Bar"), "quickCmdActionBtn");

    root->addWidget(m_btnOverflow);
    root->addWidget(m_btnAdd);
    root->addWidget(m_btnManage);
    root->addWidget(m_btnClose);

    QObject::connect(m_btnOverflow, SIGNAL(clicked()), this, SLOT(onOverflowClicked()));
    QObject::connect(m_btnAdd, SIGNAL(clicked()), this, SLOT(openAddDialog()));
    QObject::connect(m_btnManage, SIGNAL(clicked()), this, SLOT(openManageDialog()));
    QObject::connect(m_btnClose, SIGNAL(clicked()), this, SIGNAL(closeRequested()));

    setContextMenuPolicy(Qt::CustomContextMenu);
    QObject::connect(this, &QWidget::customContextMenuRequested, this, [=](const QPoint& pos) {
        QMenu menu(this);
        menu.addAction(QIcon("../private/skins/black/add2.png"), tr("Add Quick Command..."), this, SLOT(openAddDialog()));
        menu.addAction(QIcon("../private/skins/black/setting.png"), tr("Manage Quick Commands..."), this, SLOT(openManageDialog()));
        appendButtonWidthMenu(&menu);
        menu.addSeparator();
        menu.addAction(QIcon("../private/skins/black/tabclose.png"), tr("Hide Quick Command Bar"), this, SIGNAL(closeRequested()));
        menu.exec(mapToGlobal(pos));
    });
}

void QWoQuickCommandBar::seedDefaultCommands()
{
    m_items.clear();
    struct DefCmd {
        const char *label;
        const char *cmd;
        const char *group;
        bool enter;
    };
    const DefCmd defs[] = {
        { "ll",       "ls -la",           "Default", true },
        { "pwd",      "pwd",              "Default", true },
        { "df -h",    "df -h",            "Default", true },
        { "ps aux",   "ps aux",           "Default", true },
        { "clear",    "clear",            "Default", true },
        { "Ctrl+C",   "\\x03",            "Default", false }
    };
    for(int i = 0; i < static_cast<int>(sizeof(defs) / sizeof(defs[0])); ++i) {
        QuickCommandItem it;
        it.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        it.label = QString::fromLatin1(defs[i].label);
        it.command = QString::fromLatin1(defs[i].cmd);
        it.group = QString::fromLatin1(defs[i].group);
        it.appendEnter = defs[i].enter;
        it.sendToAllPanes = false;
        it.parseEscapes = true;
        m_items.append(it);
    }
}

void QWoQuickCommandBar::loadFromSettings()
{
    m_items.clear();
    bool initialized = QWoSetting::value(kQuickCmdInitializedKey, false).toBool();
    if(!initialized) {
        seedDefaultCommands();
        saveToSettings();
    }else{
        QVariantList list = QWoSetting::value(kQuickCmdItemsKey).toList();
        for(int i = 0; i < list.size(); ++i) {
            QuickCommandItem it = QuickCommandItem::fromVariantMap(list.at(i).toMap());
            if(!it.label.isEmpty() || !it.command.isEmpty()) {
                m_items.append(it);
            }
        }
    }
    m_defaultGroup = QWoSetting::value(kQuickCmdGroupKey, QStringLiteral("All")).toString();
    if(m_defaultGroup.isEmpty()) {
        m_defaultGroup = QStringLiteral("All");
    }
    m_currentGroup = resolveGroupForActiveSession();
}

void QWoQuickCommandBar::saveToSettings()
{
    QVariantList list;
    for(int i = 0; i < m_items.size(); ++i) {
        list.append(m_items.at(i).toVariantMap());
    }
    QWoSetting::setValue(kQuickCmdInitializedKey, true);
    QWoSetting::setValue(kQuickCmdItemsKey, list);
    QWoSetting::setValue(kQuickCmdGroupKey, m_defaultGroup);
}

QString QWoQuickCommandBar::resolveGroupForActiveSession() const
{
    const QString fallback = m_defaultGroup.isEmpty() ? QStringLiteral("All") : m_defaultGroup;
    if(m_activeSessionKey.isEmpty()) {
        return fallback;
    }
    if(m_activeSessionPersistent) {
        const QVariantMap map = QWoSetting::value(kQuickCmdSessionGroupsKey).toMap();
        const QString saved = map.value(m_activeSessionKey).toString();
        return saved.isEmpty() ? fallback : saved;
    }
    const QString saved = m_tempSessionGroups.value(m_activeSessionKey);
    return saved.isEmpty() ? fallback : saved;
}

void QWoQuickCommandBar::setActiveTerminal(QWoShowerWidget *widget, QWoTermWidget *pane)
{
    if(!widget || widget->showerType() == QWoShowerWidget::eSessionManager) {
        setActiveSession(QString(), false);
        return;
    }
    const bool serial = widget->showerType() == QWoShowerWidget::eSerialport;
    QString target = widget->targetName().trimmed();
    if(pane && !serial) {
        const QString paneTarget = pane->target().trimmed();
        if(pane->termType() == QWoTermWidget::ETTLocalShell) {
            setActiveSession(QStringLiteral("local:") + (paneTarget.isEmpty() ? QStringLiteral("default") : paneTarget));
            return;
        }
        if(!paneTarget.isEmpty()) {
            target = paneTarget;
        }
    }
    auto *conf = QWoSshConf::instance();
    if(target.isEmpty()) {
        setActiveSession(QString(), false);
    }else if(serial && (!conf->exists(target) || conf->find(target).type != SerialPort)) {
        setActiveSession(QStringLiteral("serial:") + target);
    }else if(conf->isTempHost(target)) {
        setActiveSession(QStringLiteral("temp:") + target, false);
    }else{
        setActiveSession(QStringLiteral("session:") + target);
    }
}

void QWoQuickCommandBar::setActiveSession(const QString &sessionKey, bool persistent)
{
    const QString normalizedKey = sessionKey.trimmed();
    const bool normalizedPersist = !normalizedKey.isEmpty() && persistent;
    if(normalizedKey == m_activeSessionKey && normalizedPersist == m_activeSessionPersistent) {
        return;
    }
    m_activeSessionKey = normalizedKey;
    m_activeSessionPersistent = normalizedPersist;
    refreshActiveGroup();
}

void QWoQuickCommandBar::refreshActiveGroup()
{
    const QString desiredGroup = resolveGroupForActiveSession();
    const QString prevGroup = m_currentGroup;
    m_currentGroup = desiredGroup;

    if(m_comboGroup != nullptr) {
        m_comboGroup->setToolTip(m_activeSessionKey.isEmpty()
            ? tr("Filter Quick Command Group (default for new sessions)")
            : tr("Filter Quick Command Group (remembered for this session)"));
        m_comboGroup->blockSignals(true);
        int idx = m_comboGroup->findData(m_currentGroup);
        if(idx < 0) {
            idx = 0;
            m_currentGroup = QStringLiteral("All");
        }
        m_comboGroup->setCurrentIndex(idx);
        m_comboGroup->blockSignals(false);
    }
    if(m_currentGroup != prevGroup) {
        rebuildButtons();
    }
}

void QWoQuickCommandBar::migrateSessionGroup(const QString &oldSessionKey, bool oldPersistent,
                                             const QString &newSessionKey, bool newPersistent, bool keepTemp)
{
    const QString oldKey = oldSessionKey.trimmed();
    const QString newKey = newSessionKey.trimmed();
    if(oldKey.isEmpty() || newKey.isEmpty() || (oldKey == newKey && oldPersistent == newPersistent)) {
        return;
    }

    QString savedGroup;
    if(oldPersistent) {
        QVariantMap map = QWoSetting::value(kQuickCmdSessionGroupsKey).toMap();
        if(map.contains(oldKey)) {
            savedGroup = map.take(oldKey).toString();
            if(newPersistent && !savedGroup.isEmpty()) {
                map.insert(newKey, savedGroup);
            }
            QWoSetting::setValue(kQuickCmdSessionGroupsKey, map);
        }
    }else if(m_tempSessionGroups.contains(oldKey)) {
        savedGroup = keepTemp ? m_tempSessionGroups.value(oldKey) : m_tempSessionGroups.take(oldKey);
        if(newPersistent && !savedGroup.isEmpty()) {
            QVariantMap map = QWoSetting::value(kQuickCmdSessionGroupsKey).toMap();
            map.insert(newKey, savedGroup);
            QWoSetting::setValue(kQuickCmdSessionGroupsKey, map);
        }
    }
    if(!newPersistent && !savedGroup.isEmpty()) {
        m_tempSessionGroups.insert(newKey, savedGroup);
    }

    if(!keepTemp && m_activeSessionKey == oldKey && m_activeSessionPersistent == oldPersistent) {
        m_activeSessionKey = newKey;
        m_activeSessionPersistent = newPersistent;
    }
    // The active pane may already have switched keys before the binding moved.
    if(m_activeSessionKey == newKey && m_activeSessionPersistent == newPersistent) {
        refreshActiveGroup();
    }
}

void QWoQuickCommandBar::removeSessionGroup(const QString &key, bool persistent)
{
    if(persistent) {
        QVariantMap groups = QWoSetting::value(kQuickCmdSessionGroupsKey).toMap();
        if(groups.remove(key)) {
            QWoSetting::setValue(kQuickCmdSessionGroupsKey, groups);
        }
    }else{
        m_tempSessionGroups.remove(key);
    }
    if(m_activeSessionKey == key && m_activeSessionPersistent == persistent) {
        refreshActiveGroup();
    }
}

QStringList QWoQuickCommandBar::allGroups() const
{
    QStringList groups;
    groups.append(QStringLiteral("Default"));
    for(int i = 0; i < m_items.size(); ++i) {
        const QString &g = m_items.at(i).group;
        if(!g.isEmpty() && !groups.contains(g)) {
            groups.append(g);
        }
    }
    return groups;
}

void QWoQuickCommandBar::refreshGroups()
{
    if(m_comboGroup == nullptr) {
        return;
    }
    m_comboGroup->blockSignals(true);
    m_comboGroup->clear();
    m_comboGroup->addItem(tr("All"), QStringLiteral("All"));
    QStringList groups = allGroups();
    for(int i = 0; i < groups.size(); ++i) {
        m_comboGroup->addItem(groups.at(i), groups.at(i));
    }
    int idx = m_comboGroup->findData(m_currentGroup);
    if(idx < 0) {
        idx = 0;
        m_currentGroup = QStringLiteral("All");
    }
    m_comboGroup->setCurrentIndex(idx);
    m_comboGroup->blockSignals(false);
}

QToolButton *QWoQuickCommandBar::createCommandButton(const QuickCommandItem &it, QWidget *parent, int maxWidth)
{
    QToolButton *btn = new QToolButton(parent);
    btn->setObjectName("quickCmdBtn");
    btn->setToolButtonStyle(Qt::ToolButtonTextOnly);
    btn->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    btn->setProperty("quickCmdId", it.id);
    btn->setFixedHeight(25);
    btn->setContextMenuPolicy(Qt::CustomContextMenu);

    if(!it.color.isEmpty()) {
        btn->setStyleSheet(QString("QToolButton#quickCmdBtn { border-left: 3px solid %1; }").arg(it.color));
    }
    updateButtonMetrics(btn, it, maxWidth);
    return btn;
}

void QWoQuickCommandBar::updateButtonMetrics(QToolButton *btn, const QuickCommandItem &it, int maxWidth)
{
    const QString displayText = it.label.isEmpty() ? it.command.left(16) : it.label;
    btn->ensurePolished();
    const int textW = btn->fontMetrics().horizontalAdvance(displayText);
    const int padW = it.color.isEmpty() ? 12 : 15;
    const int cfgWidth = QWoSetting::quickCommandButtonWidth();
    const bool fixedWidth = QWoSetting::quickCommandButtonFixedWidth();
    const int preferred = resolveButtonWidth(textW, padW, cfgWidth, fixedWidth);
    const int btnW = maxWidth > 0 ? qMin(preferred, maxWidth) : preferred;

    QString shownText = displayText;
    const bool elided = textW + padW > btnW;
    if(elided) {
        shownText = btn->fontMetrics().elidedText(displayText, Qt::ElideRight, qMax(8, btnW - padW));
    }
    // Escape '&' so labels containing '&' display literally instead of being eaten as mnemonics
    QString qtText = shownText;
    qtText.replace(QLatin1Char('&'), QStringLiteral("&&"));
    btn->setText(qtText);
    btn->setFixedWidth(btnW);

    QString tip;
    if(elided) {
        tip = displayText + QLatin1Char('\n');
    }
    tip += it.command;
    if(hasDelayedSteps(it)) {
        tip += tr("\n[Timed / Delayed Sequence]");
    }
    if(it.appendEnter) {
        tip += tr("  [Enter]");
    }
    if(it.sendToAllPanes) {
        tip += tr("  [All Panes]");
    }
    btn->setToolTip(tip);
}

void QWoQuickCommandBar::refreshDisplayMetrics()
{
    // Reuse the current buttons so scrolling and focus survive a screen change.
    int index = 0;
    for(const QuickCommandItem &it : qAsConst(m_items)) {
        if(m_currentGroup != QStringLiteral("All") && it.group != m_currentGroup) {
            continue;
        }
        if(QToolButton *btn = m_cmdButtons.value(index++)) {
            updateButtonMetrics(btn, it, 0);
        }
    }
    QTimer::singleShot(0, this, &QWoQuickCommandBar::updateOverflowButton);
}

void QWoQuickCommandBar::executeItemById(const QString &id, bool forceAllPanes)
{
    int pos = findIndexById(id);
    if(pos < 0) {
        return;
    }
    const QuickCommandItem &cur = m_items.at(pos);
    const bool allPanes = forceAllPanes || cur.sendToAllPanes;
    QList<QuickCommandStep> steps = buildSteps(cur);
    if(steps.size() == 1 && steps.first().delayMs == 0) {
        emit sendCommandRequested(steps.first().payload, allPanes);
    }else if(!steps.isEmpty()) {
        emit sendCommandSequenceRequested(cur.label, steps, allPanes);
    }
}

void QWoQuickCommandBar::rebuildButtons()
{
    if(m_btnLayout == nullptr) {
        return;
    }
    m_cmdButtons.clear();
    while(m_btnLayout->count() > 0) {
        QLayoutItem *li = m_btnLayout->takeAt(0);
        if(li->widget()) {
            li->widget()->deleteLater();
        }
        delete li;
    }

    int visibleCount = 0;
    for(int i = 0; i < m_items.size(); ++i) {
        const QuickCommandItem &it = m_items.at(i);
        if(m_currentGroup != QStringLiteral("All") && it.group != m_currentGroup) {
            continue;
        }
        QToolButton *btn = createCommandButton(it, m_btnContainer);
        QString itemId = it.id;
        QObject::connect(btn, &QToolButton::clicked, this, [=]() {
            executeItemById(itemId, false);
        });
        QObject::connect(btn, SIGNAL(customContextMenuRequested(QPoint)), this, SLOT(onButtonContextMenu(QPoint)));

        m_btnLayout->addWidget(btn);
        m_cmdButtons.append(btn);
        ++visibleCount;
    }

    if(visibleCount == 0) {
        QLabel *emptyLbl = new QLabel(tr("Click '+' to add custom quick command buttons..."), m_btnContainer);
        emptyLbl->setObjectName("quickCmdEmptyHint");
        m_btnLayout->addWidget(emptyLbl);
    }
    m_btnLayout->addStretch(1);
    if(m_scrollArea && m_scrollArea->horizontalScrollBar()) {
        m_scrollArea->horizontalScrollBar()->setValue(0);
    }
    QTimer::singleShot(0, this, SLOT(updateOverflowButton()));
}

bool QWoQuickCommandBar::eventFilter(QObject *obj, QEvent *ev)
{
    if(m_overflowPopup && obj == m_overflowPopup && ev->type() == QEvent::Hide) {
        m_lastOverflowHideMs = QDateTime::currentMSecsSinceEpoch();
    }
    if(m_scrollArea && obj == m_scrollArea->viewport()) {
        if(ev->type() == QEvent::Resize) {
            QTimer::singleShot(0, this, SLOT(updateOverflowButton()));
        }else if(ev->type() == QEvent::Wheel) {
            QWheelEvent *we = static_cast<QWheelEvent*>(ev);
            QScrollBar *hbar = m_scrollArea->horizontalScrollBar();
            if(hbar && hbar->maximum() > 0) {
                int delta = we->angleDelta().y();
                if(delta == 0) {
                    delta = we->angleDelta().x();
                }
                if(delta != 0) {
                    hbar->setValue(hbar->value() - (delta > 0 ? 48 : -48));
                    return true;
                }
            }
        }
    }
    return QWidget::eventFilter(obj, ev);
}

void QWoQuickCommandBar::resizeEvent(QResizeEvent *ev)
{
    QWidget::resizeEvent(ev);
    QTimer::singleShot(0, this, SLOT(updateOverflowButton()));
}

void QWoQuickCommandBar::showEvent(QShowEvent *ev)
{
    QWidget::showEvent(ev);
    QTimer::singleShot(0, this, SLOT(updateOverflowButton()));
}

QStringList QWoQuickCommandBar::collectHiddenItemIds() const
{
    QStringList hiddenIds;
    if(m_scrollArea == nullptr || m_scrollArea->viewport() == nullptr || m_cmdButtons.isEmpty()) {
        return hiddenIds;
    }
    const int scrollX = m_scrollArea->horizontalScrollBar() ? m_scrollArea->horizontalScrollBar()->value() : 0;
    const int viewW = m_scrollArea->viewport()->width();
    if(viewW <= 0) {
        return hiddenIds;
    }
    for(const QPointer<QToolButton> &btn : m_cmdButtons) {
        if(btn == nullptr) {
            continue;
        }
        const QRect g = btn->geometry();
        // Treat any button partially or completely outside the visible viewport as hidden/overflowed
        if(g.left() < scrollX || g.right() >= scrollX + viewW) {
            hiddenIds.append(btn->property("quickCmdId").toString());
        }
    }
    return hiddenIds;
}

void QWoQuickCommandBar::updateOverflowButton()
{
    if(m_btnOverflow == nullptr) {
        return;
    }
    const QStringList hiddenIds = collectHiddenItemIds();
    const bool hasHidden = !hiddenIds.isEmpty();
    if(m_btnOverflow->isVisible() != hasHidden) {
        m_btnOverflow->setVisible(hasHidden);
        // Re-check once after showing/hiding the overflow button shifts viewport width by 24px
        QTimer::singleShot(0, this, SLOT(updateOverflowButton()));
        return;
    }
    if(hasHidden) {
        m_btnOverflow->setToolTip(tr("Show %1 hidden quick command(s)").arg(hiddenIds.size()));
    }
}

void QWoQuickCommandBar::onOverflowClicked()
{
    if(m_btnOverflow == nullptr) {
        return;
    }
    if(m_overflowPopup && m_overflowPopup->isVisible()) {
        m_overflowPopup->close();
        return;
    }
    if(QDateTime::currentMSecsSinceEpoch() - m_lastOverflowHideMs < 250) {
        return;
    }
    const QStringList hiddenIds = collectHiddenItemIds();
    if(hiddenIds.isEmpty()) {
        updateOverflowButton();
        return;
    }

    QFrame *popup = new QFrame(this, Qt::Popup | Qt::FramelessWindowHint);
    popup->setAttribute(Qt::WA_DeleteOnClose, true);
    popup->setObjectName("quickCmdOverflowPopup");
    popup->setFrameShape(QFrame::StyledPanel);
    popup->installEventFilter(this);
    m_overflowPopup = popup;

    QVBoxLayout *outer = new QVBoxLayout(popup);
    outer->setContentsMargins(6, 6, 6, 6);
    outer->setSpacing(4);

    QScrollArea *scroll = new QScrollArea(popup);
    scroll->setObjectName("quickCmdOverflowScroll");
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);

    QWidget *gridHost = new QWidget(scroll);
    gridHost->setObjectName("quickCmdContainer");
    QVBoxLayout *rowsLayout = new QVBoxLayout(gridHost);
    rowsLayout->setContentsMargins(2, 2, 2, 2);
    rowsLayout->setSpacing(4);

    const QPoint anchor = m_btnOverflow->mapToGlobal(QPoint(m_btnOverflow->width() - 1, 0));
    QScreen *screen = QGuiApplication::screenAt(anchor);
    if(!screen) {
        screen = QGuiApplication::primaryScreen();
    }
    const QRect available = screen->availableGeometry().adjusted(4, 4, -4, -4);
    const int scrollWidth = scroll->verticalScrollBar()->sizeHint().width();
    // Reserve space for margins and a potential scrollbar before measuring any row.
    const int maxRowWidth = qMin(qBound(340, width() - 40, 620),
                                 qMax(22, available.width() - 24 - scrollWidth));
    const int hSpacing = 3;

    QHBoxLayout *curRow = new QHBoxLayout();
    curRow->setContentsMargins(0, 0, 0, 0);
    curRow->setSpacing(hSpacing);
    rowsLayout->addLayout(curRow);

    int curRowWidth = 0;
    int maxUsedWidth = 0;
    int rowCount = 1;

    for(const QString &id : hiddenIds) {
        int idx = findIndexById(id);
        if(idx < 0) {
            continue;
        }
        const QuickCommandItem &it = m_items.at(idx);
        QToolButton *btn = createCommandButton(it, gridHost, maxRowWidth);
        const int bw = qMax(22, btn->width());

        if(curRowWidth > 0 && curRowWidth + hSpacing + bw > maxRowWidth) {
            curRow->addStretch(1);
            if(curRowWidth > maxUsedWidth) {
                maxUsedWidth = curRowWidth;
            }
            curRow = new QHBoxLayout();
            curRow->setContentsMargins(0, 0, 0, 0);
            curRow->setSpacing(hSpacing);
            rowsLayout->addLayout(curRow);
            curRowWidth = 0;
            rowCount++;
        }

        curRow->addWidget(btn);
        curRowWidth += (curRowWidth > 0 ? hSpacing : 0) + bw;
        if(curRowWidth > maxUsedWidth) {
            maxUsedWidth = curRowWidth;
        }

        QPointer<QFrame> popupGuard(popup);
        QObject::connect(btn, &QToolButton::clicked, this, [=]() {
            if(popupGuard) {
                popupGuard->close();
            }
            executeItemById(id, false);
        });
        QObject::connect(btn, &QToolButton::customContextMenuRequested, this, [=](const QPoint &pt) {
            const QPoint gp = btn->mapToGlobal(pt);
            if(popupGuard) {
                popupGuard->close();
            }
            showItemContextMenu(id, gp);
        });
    }
    curRow->addStretch(1);
    rowsLayout->addStretch(1);

    scroll->setWidget(gridHost);
    outer->addWidget(scroll);

    const int contentH = rowCount * 21 + qMax(0, rowCount - 1) * 4 + 8;
    const int popupH = qMin(qMin(contentH, 320) + 14, available.height());
    const bool needVScroll = contentH + 14 > popupH;
    const int popupW = qMin(available.width(), qMax(180, maxUsedWidth + 24 + (needVScroll ? scrollWidth : 0)));
    popup->resize(popupW, popupH);

    const int px = qBound(available.left(), anchor.x() + 1 - popupW, available.right() + 1 - popupW);
    int py = anchor.y() - popupH - 2;
    if(py < available.top()) {
        py = anchor.y() + m_btnOverflow->height() + 2;
    }
    popup->move(px, qBound(available.top(), py, available.bottom() + 1 - popupH));
    popup->show();
}

void QWoQuickCommandBar::onGroupChanged(int index)
{
    if(m_comboGroup == nullptr || index < 0) {
        return;
    }
    m_currentGroup = m_comboGroup->itemData(index).toString();
    if(m_currentGroup.isEmpty()) {
        m_currentGroup = QStringLiteral("All");
    }
    if(m_activeSessionKey.isEmpty()) {
        m_defaultGroup = m_currentGroup;
        QWoSetting::setValue(kQuickCmdGroupKey, m_defaultGroup);
    }else if(m_activeSessionPersistent) {
        QVariantMap map = QWoSetting::value(kQuickCmdSessionGroupsKey).toMap();
        map.insert(m_activeSessionKey, m_currentGroup);
        QWoSetting::setValue(kQuickCmdSessionGroupsKey, map);
    }else{
        m_tempSessionGroups.insert(m_activeSessionKey, m_currentGroup);
    }
    rebuildButtons();
}

void QWoQuickCommandBar::onButtonContextMenu(const QPoint &pos)
{
    QToolButton *btn = qobject_cast<QToolButton*>(sender());
    if(btn == nullptr) {
        return;
    }
    QString id = btn->property("quickCmdId").toString();
    showItemContextMenu(id, btn->mapToGlobal(pos));
}

void QWoQuickCommandBar::showItemContextMenu(const QString &id, const QPoint &globalPos)
{
    int idx = findIndexById(id);
    if(idx < 0) {
        return;
    }

    QMenu menu(this);
    menu.addAction(QIcon("../private/skins/black/enter.png"), tr("Send Command"), this, [=]() {
        executeItemById(id, false);
    });
    menu.addAction(QIcon("../private/skins/black/merge.png"), tr("Send to All Panes in Tab"), this, [=]() {
        executeItemById(id, true);
    });
    menu.addSeparator();
    menu.addAction(QIcon("../private/skins/black/edit.png"), tr("Edit..."), this, [=]() {
        int p = findIndexById(id);
        if(p >= 0) {
            QuickCommandItem copy = m_items.at(p);
            if(showEditDialog(&copy, false)) {
                m_items[p] = copy;
                saveToSettings();
                refreshGroups();
                rebuildButtons();
            }
        }
    });
    menu.addAction(QIcon("../private/skins/black/copy.png"), tr("Duplicate"), this, [=]() {
        int p = findIndexById(id);
        if(p >= 0) {
            QuickCommandItem copy = m_items.at(p);
            copy.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
            copy.label += tr(" (Copy)");
            m_items.insert(p + 1, copy);
            saveToSettings();
            refreshGroups();
            rebuildButtons();
        }
    });
    auto matchesCurrentGroup = [this](const QuickCommandItem &it) -> bool {
        if(m_currentGroup.isEmpty()) {
            return true;
        }
        const QString g = it.group.trimmed().isEmpty() ? QStringLiteral("Default") : it.group.trimmed();
        return g == m_currentGroup;
    };
    int prevVisible = -1;
    for(int k = idx - 1; k >= 0; --k) {
        if(matchesCurrentGroup(m_items.at(k))) {
            prevVisible = k;
            break;
        }
    }
    int nextVisible = -1;
    for(int k = idx + 1; k < m_items.size(); ++k) {
        if(matchesCurrentGroup(m_items.at(k))) {
            nextVisible = k;
            break;
        }
    }
    if(prevVisible >= 0) {
        menu.addAction(tr("Move Left"), this, [=]() {
            int p = findIndexById(id);
            if(p > 0) {
                for(int k = p - 1; k >= 0; --k) {
                    if(matchesCurrentGroup(m_items.at(k))) {
                        m_items.swapItemsAt(p, k);
                        saveToSettings();
                        rebuildButtons();
                        break;
                    }
                }
            }
        });
    }
    if(nextVisible >= 0) {
        menu.addAction(tr("Move Right"), this, [=]() {
            int p = findIndexById(id);
            if(p >= 0) {
                for(int k = p + 1; k < m_items.size(); ++k) {
                    if(matchesCurrentGroup(m_items.at(k))) {
                        m_items.swapItemsAt(p, k);
                        saveToSettings();
                        rebuildButtons();
                        break;
                    }
                }
            }
        });
    }
    menu.addSeparator();
    appendButtonWidthMenu(&menu);
    menu.addSeparator();
    menu.addAction(QIcon("../private/skins/black/delete.png"), tr("Delete"), this, [=]() {
        int p = findIndexById(id);
        if(p >= 0) {
            m_items.removeAt(p);
            saveToSettings();
            refreshGroups();
            rebuildButtons();
        }
    });
    menu.exec(globalPos);
}

void QWoQuickCommandBar::appendButtonWidthMenu(QMenu *menu)
{
    if(menu == nullptr) {
        return;
    }
    QMenu *widthMenu = menu->addMenu(tr("Button Width"));
    const int curWidth = QWoSetting::quickCommandButtonWidth();
    const bool curFixed = QWoSetting::quickCommandButtonFixedWidth();

    const int presets[] = { 0, 60, 80, 100, 120, 160 };
    bool matchedPreset = false;
    for(int w : presets) {
        const QString title = (w == 0) ? tr("Auto (Fit Text)") : tr("%1 px").arg(w);
        QAction *act = widthMenu->addAction(title);
        act->setCheckable(true);
        if(curWidth == w) {
            act->setChecked(true);
            matchedPreset = true;
        }
        QObject::connect(act, &QAction::triggered, this, [this, w]() {
            QWoSetting::setQuickCommandButtonWidth(w);
            rebuildButtons();
        });
    }

    QAction *actCustom = widthMenu->addAction(
        (!matchedPreset && curWidth > 0) ? tr("Custom (%1 px)...").arg(curWidth) : tr("Custom..."));
    actCustom->setCheckable(!matchedPreset && curWidth > 0);
    actCustom->setChecked(!matchedPreset && curWidth > 0);
    QObject::connect(actCustom, &QAction::triggered, this, [this]() {
        bool ok = false;
        const int cur = QWoSetting::quickCommandButtonWidth();
        const int val = QInputDialog::getInt(
            this,
            tr("Quick Command Button Width"),
            tr("Button width in pixels (0 = Auto fit text, 24–300 px):"),
            cur > 0 ? cur : 80,
            0,
            300,
            10,
            &ok);
        if(ok) {
            QWoSetting::setQuickCommandButtonWidth(val);
            rebuildButtons();
        }
    });

    widthMenu->addSeparator();
    QAction *actFixed = widthMenu->addAction(tr("Fixed Uniform Width (Truncate Long Labels)"));
    actFixed->setCheckable(true);
    actFixed->setChecked(curFixed);
    actFixed->setEnabled(curWidth > 0);
    QObject::connect(actFixed, &QAction::toggled, this, [this](bool on) {
        QWoSetting::setQuickCommandButtonFixedWidth(on);
        rebuildButtons();
    });
}

int QWoQuickCommandBar::findIndexById(const QString &id) const
{
    for(int i = 0; i < m_items.size(); ++i) {
        if(m_items.at(i).id == id) {
            return i;
        }
    }
    return -1;
}

bool QWoQuickCommandBar::showEditDialog(QuickCommandItem *item, bool isNew)
{
    if(item == nullptr) {
        return false;
    }
    QDialog dlg(this);
    dlg.setWindowTitle(isNew ? tr("Add Quick Command") : tr("Edit Quick Command"));
    dlg.setWindowFlags(dlg.windowFlags() & ~Qt::WindowContextHelpButtonHint);
    dlg.resize(500, 390);

    QVBoxLayout *vlay = new QVBoxLayout(&dlg);
    vlay->setContentsMargins(14, 12, 14, 12);
    vlay->setSpacing(10);

    QFormLayout *form = new QFormLayout();
    form->setSpacing(8);

    QLineEdit *editLabel = new QLineEdit(item->label, &dlg);
    editLabel->setPlaceholderText(tr("Button text, e.g. Restart Nginx"));
    form->addRow(tr("Label:"), editLabel);

    QComboBox *comboGrp = new QComboBox(&dlg);
    comboGrp->setEditable(true);
    QStringList groups = allGroups();
    for(int i = 0; i < groups.size(); ++i) {
        comboGrp->addItem(groups.at(i));
    }
    comboGrp->setCurrentText(item->group.isEmpty() ? QStringLiteral("Default") : item->group);
    form->addRow(tr("Group:"), comboGrp);

    // Command editor with per-line delay helper bar
    QWidget *cmdBox = new QWidget(&dlg);
    QVBoxLayout *cmdBoxLayout = new QVBoxLayout(cmdBox);
    cmdBoxLayout->setContentsMargins(0, 0, 0, 0);
    cmdBoxLayout->setSpacing(4);

    QHBoxLayout *delayHelperRow = new QHBoxLayout();
    delayHelperRow->setContentsMargins(0, 0, 0, 0);
    delayHelperRow->setSpacing(4);
    QLabel *lblDelaySec = new QLabel(tr("Line delay (s):"), cmdBox);
    QDoubleSpinBox *spinDelay = new QDoubleSpinBox(cmdBox);
    spinDelay->setRange(0.1, 3600.0);
    spinDelay->setDecimals(1);
    spinDelay->setSingleStep(0.5);
    spinDelay->setValue(1.0);
    spinDelay->setFixedWidth(74);
    QPushButton *btnInsertDelayLine = new QPushButton(tr("+ Delay Line"), cmdBox);
    btnInsertDelayLine->setToolTip(tr("Insert a standalone @delay line at cursor"));
    QPushButton *btnPrefixLineDelay = new QPushButton(tr("+ Prefix Line"), cmdBox);
    btnPrefixLineDelay->setToolTip(tr("Add @delay(x) prefix to the current line"));
    delayHelperRow->addWidget(lblDelaySec);
    delayHelperRow->addWidget(spinDelay);
    delayHelperRow->addWidget(btnInsertDelayLine);
    delayHelperRow->addWidget(btnPrefixLineDelay);
    delayHelperRow->addStretch(1);
    cmdBoxLayout->addLayout(delayHelperRow);

    QPlainTextEdit *editCmd = new QPlainTextEdit(item->command, cmdBox);
    editCmd->setPlaceholderText(tr("One command per line. Supports per-line delay:\n  sudo su -\n  @delay 1.5\n  whoami\nor inline prefix:\n  @delay(2) ls -la"));
    editCmd->setMinimumHeight(110);
    cmdBoxLayout->addWidget(editCmd);

    QLabel *lblDelayHint = new QLabel(tr("Syntax: \"@delay 2\" on its own line, or \"@delay(1.5) cmd\" at line start (supports decimals & ms).\nNote: Quick commands are stored in plain settings; avoid saving sensitive passwords."), cmdBox);
    lblDelayHint->setWordWrap(true);
    lblDelayHint->setStyleSheet("color: #8e949e; font-size: 8.5pt;");
    cmdBoxLayout->addWidget(lblDelayHint);

    auto formatSec = [](double sec) -> QString {
        if(qAbs(sec - qRound(sec)) < 0.001) {
            return QString::number(qRound(sec));
        }
        return QString::number(sec, 'f', 1);
    };

    QObject::connect(btnInsertDelayLine, &QPushButton::clicked, &dlg, [=]() {
        QTextCursor c = editCmd->textCursor();
        QString directive = QString("@delay %1").arg(formatSec(spinDelay->value()));
        if(!c.atBlockStart()) {
            c.insertText("\n");
        }
        c.insertText(directive + "\n");
        editCmd->setTextCursor(c);
        editCmd->setFocus();
    });

    QObject::connect(btnPrefixLineDelay, &QPushButton::clicked, &dlg, [=]() {
        QTextCursor c = editCmd->textCursor();
        c.movePosition(QTextCursor::StartOfBlock);
        QString lineText = c.block().text();
        int existingMs = 0;
        QString remainder;
        if(CrtButtonBarParser::Detail::matchInlineDelayPrefix(lineText, &existingMs, &remainder)) {
            c.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
            c.insertText(QString("@delay(%1) %2").arg(formatSec(spinDelay->value()), remainder));
        }else{
            c.insertText(QString("@delay(%1) ").arg(formatSec(spinDelay->value())));
        }
        editCmd->setTextCursor(c);
        editCmd->setFocus();
    });

    form->addRow(tr("Command:"), cmdBox);

    // Optional color accent
    QHBoxLayout *colorRow = new QHBoxLayout();
    QLineEdit *editColor = new QLineEdit(item->color, &dlg);
    editColor->setPlaceholderText(tr("Optional accent color (e.g. #4ec9b0)"));
    QPushButton *btnPick = new QPushButton(tr("Pick..."), &dlg);
    QPushButton *btnClrColor = new QPushButton(tr("Clear"), &dlg);
    colorRow->addWidget(editColor, 1);
    colorRow->addWidget(btnPick);
    colorRow->addWidget(btnClrColor);
    form->addRow(tr("Color:"), colorRow);

    QObject::connect(btnPick, &QPushButton::clicked, &dlg, [&]() {
        QColor init = editColor->text().isEmpty() ? QColor("#007acc") : QColor(editColor->text());
        QColor c = QColorDialog::getColor(init, &dlg, tr("Choose Accent Color"));
        if(c.isValid()) {
            editColor->setText(c.name());
        }
    });
    QObject::connect(btnClrColor, &QPushButton::clicked, &dlg, [&]() {
        editColor->clear();
    });

    vlay->addLayout(form);

    QCheckBox *chkEnter = new QCheckBox(tr("Append Enter (CR) automatically"), &dlg);
    chkEnter->setChecked(item->appendEnter);
    QCheckBox *chkAll = new QCheckBox(tr("Send to all split panes in active tab"), &dlg);
    chkAll->setChecked(item->sendToAllPanes);
    QCheckBox *chkEsc = new QCheckBox(tr("Parse escape sequences (\\r, \\n, \\t, \\x03)"), &dlg);
    chkEsc->setChecked(item->parseEscapes);
    QCheckBox *chkCrtEsc = new QCheckBox(tr("SecureCRT escape extensions (\\p 1s pause, \\b, octal \\003)"), &dlg);
    chkCrtEsc->setChecked(item->crtEscapes);
    chkCrtEsc->setEnabled(item->parseEscapes);
    QObject::connect(chkEsc, &QCheckBox::toggled, chkCrtEsc, &QCheckBox::setEnabled);

    vlay->addWidget(chkEnter);
    vlay->addWidget(chkAll);
    vlay->addWidget(chkEsc);
    vlay->addWidget(chkCrtEsc);

    QDialogButtonBox *box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    vlay->addWidget(box);
    QObject::connect(box, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    QObject::connect(box, &QDialogButtonBox::accepted, &dlg, [&]() {
        if(editLabel->text().trimmed().isEmpty() && editCmd->toPlainText().isEmpty()) {
            QKxMessageBox::warning(&dlg, tr("Warning"), tr("Please enter a label or command."));
            return;
        }
        dlg.accept();
    });

    if(dlg.exec() != QDialog::Accepted) {
        return false;
    }

    item->label = editLabel->text().trimmed();
    item->command = editCmd->toPlainText();
    if(item->label.isEmpty()) {
        item->label = item->command.trimmed().left(16);
    }
    item->group = comboGrp->currentText().trimmed();
    if(item->group.isEmpty()) {
        item->group = QStringLiteral("Default");
    }
    item->color = editColor->text().trimmed();
    item->appendEnter = chkEnter->isChecked();
    item->sendToAllPanes = chkAll->isChecked();
    item->parseEscapes = chkEsc->isChecked();
    item->crtEscapes = chkCrtEsc->isChecked();
    return true;
}

void QWoQuickCommandBar::openAddDialog()
{
    openAddDialogWithPreset(QString(), true, true);
}

void QWoQuickCommandBar::openAddDialogWithPreset(const QString &command, bool appendEnter, bool parseEscapes)
{
    QuickCommandItem it;
    it.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    it.command = command;
    it.appendEnter = appendEnter;
    it.parseEscapes = parseEscapes;
    if(!command.trimmed().isEmpty()) {
        it.label = command.section(QLatin1Char('\n'), 0, 0).trimmed().left(16);
    }
    if(m_currentGroup != QStringLiteral("All")) {
        it.group = m_currentGroup;
    }
    if(showEditDialog(&it, true)) {
        m_items.append(it);
        saveToSettings();
        refreshGroups();
        rebuildButtons();
    }
}

void QWoQuickCommandBar::openManageDialog()
{
    QDialog dlg(this);
    dlg.setWindowTitle(tr("Manage Quick Commands"));
    dlg.setWindowFlags(dlg.windowFlags() & ~Qt::WindowContextHelpButtonHint);
    dlg.resize(680, 420);

    QVBoxLayout *vlay = new QVBoxLayout(&dlg);
    vlay->setContentsMargins(12, 10, 12, 10);
    vlay->setSpacing(8);

    QTreeWidget *tree = new QTreeWidget(&dlg);
    tree->setColumnCount(4);
    tree->setHeaderLabels(QStringList() << tr("Label") << tr("Group") << tr("Command") << tr("Options"));
    tree->setRootIsDecorated(false);
    tree->setSelectionBehavior(QAbstractItemView::SelectRows);
    tree->setEditTriggers(QAbstractItemView::NoEditTriggers);
    tree->setColumnWidth(0, 130);
    tree->setColumnWidth(1, 90);
    tree->setColumnWidth(2, 290);
    tree->header()->setStretchLastSection(true);
    vlay->addWidget(tree, 1);

    auto populateTree = [&]() {
        tree->clear();
        for(int i = 0; i < m_items.size(); ++i) {
            const QuickCommandItem &it = m_items.at(i);
            QTreeWidgetItem *row = new QTreeWidgetItem(tree);
            row->setText(0, it.label);
            row->setText(1, it.group);
            QString preview = it.command;
            preview.replace('\n', " \\n ");
            row->setText(2, preview);
            QStringList opts;
            if(hasDelayedSteps(it)) opts << "Delay";
            if(it.appendEnter) opts << "Enter";
            if(it.sendToAllPanes) opts << "AllPanes";
            if(it.parseEscapes) opts << "Escapes";
            row->setText(3, opts.join(", "));
            row->setData(0, Qt::UserRole, it.id);
        }
    };
    populateTree();

    QHBoxLayout *widthRow = new QHBoxLayout();
    widthRow->setSpacing(8);
    QLabel *lblBtnWidth = new QLabel(tr("Button width:"), &dlg);
    QSpinBox *spinBtnWidth = new QSpinBox(&dlg);
    spinBtnWidth->setRange(20, 300);
    spinBtnWidth->setSingleStep(10);
    spinBtnWidth->setSuffix(tr(" px"));
    spinBtnWidth->setSpecialValueText(tr("Auto (Fit Text)"));
    spinBtnWidth->setKeyboardTracking(false);
    spinBtnWidth->setMinimumWidth(135);
    const int savedBtnWidth = QWoSetting::quickCommandButtonWidth();
    spinBtnWidth->setValue(savedBtnWidth > 0 ? savedBtnWidth : 20);
    spinBtnWidth->setToolTip(tr("Customize quick command button width. Set to Auto to fit each button's label text."));

    QCheckBox *chkFixedWidth = new QCheckBox(tr("Fixed uniform width (truncate long labels)"), &dlg);
    chkFixedWidth->setChecked(QWoSetting::quickCommandButtonFixedWidth());
    chkFixedWidth->setEnabled(savedBtnWidth > 0);
    chkFixedWidth->setToolTip(tr("When unchecked, custom width acts as minimum width so long labels still expand; when checked, all buttons share the exact width."));

    QObject::connect(spinBtnWidth, static_cast<void(QSpinBox::*)(int)>(&QSpinBox::valueChanged), &dlg, [this, chkFixedWidth](int v) {
        const int px = (v <= 20) ? 0 : v;
        QWoSetting::setQuickCommandButtonWidth(px);
        chkFixedWidth->setEnabled(px > 0);
        rebuildButtons();
    });
    QObject::connect(chkFixedWidth, &QCheckBox::toggled, &dlg, [this](bool on) {
        QWoSetting::setQuickCommandButtonFixedWidth(on);
        rebuildButtons();
    });

    widthRow->addWidget(lblBtnWidth);
    widthRow->addWidget(spinBtnWidth);
    widthRow->addWidget(chkFixedWidth);
    widthRow->addStretch(1);
    vlay->addLayout(widthRow);

    QHBoxLayout *btnRow = new QHBoxLayout();
    QPushButton *btnAdd = new QPushButton(QIcon("../private/skins/black/add2.png"), tr("Add"), &dlg);
    QPushButton *btnEdit = new QPushButton(QIcon("../private/skins/black/edit.png"), tr("Edit"), &dlg);
    QPushButton *btnDel = new QPushButton(QIcon("../private/skins/black/delete.png"), tr("Delete"), &dlg);
    QPushButton *btnUp = new QPushButton(tr("Up"), &dlg);
    QPushButton *btnDown = new QPushButton(tr("Down"), &dlg);
    QPushButton *btnImportCrt = new QPushButton(tr("Import CRT..."), &dlg);
    btnImportCrt->setToolTip(tr("Import quick commands from a SecureCRT Button Bar .ini file"));
    QPushButton *btnReset = new QPushButton(tr("Reset Defaults"), &dlg);
    QPushButton *btnClose = new QPushButton(tr("Close"), &dlg);

    btnRow->addWidget(btnAdd);
    btnRow->addWidget(btnEdit);
    btnRow->addWidget(btnDel);
    btnRow->addWidget(btnUp);
    btnRow->addWidget(btnDown);
    btnRow->addStretch(1);
    btnRow->addWidget(btnImportCrt);
    btnRow->addWidget(btnReset);
    btnRow->addWidget(btnClose);
    vlay->addLayout(btnRow);

    QObject::connect(btnAdd, &QPushButton::clicked, &dlg, [&]() {
        QuickCommandItem it;
        it.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        if(showEditDialog(&it, true)) {
            m_items.append(it);
            saveToSettings();
            populateTree();
        }
    });

    auto doEdit = [&]() {
        QTreeWidgetItem *cur = tree->currentItem();
        if(!cur) return;
        int idx = findIndexById(cur->data(0, Qt::UserRole).toString());
        if(idx < 0) return;
        QuickCommandItem copy = m_items.at(idx);
        if(showEditDialog(&copy, false)) {
            m_items[idx] = copy;
            saveToSettings();
            populateTree();
            if(idx < tree->topLevelItemCount()) {
                tree->setCurrentItem(tree->topLevelItem(idx));
            }
        }
    };

    QObject::connect(btnEdit, &QPushButton::clicked, &dlg, doEdit);
    QObject::connect(tree, &QTreeWidget::itemDoubleClicked, &dlg, [&](QTreeWidgetItem*, int) { doEdit(); });

    QObject::connect(btnDel, &QPushButton::clicked, &dlg, [&]() {
        QTreeWidgetItem *cur = tree->currentItem();
        if(!cur) return;
        int idx = findIndexById(cur->data(0, Qt::UserRole).toString());
        if(idx >= 0) {
            m_items.removeAt(idx);
            saveToSettings();
            populateTree();
        }
    });

    QObject::connect(btnUp, &QPushButton::clicked, &dlg, [&]() {
        QTreeWidgetItem *cur = tree->currentItem();
        if(!cur) return;
        int idx = findIndexById(cur->data(0, Qt::UserRole).toString());
        if(idx > 0) {
            m_items.swapItemsAt(idx, idx - 1);
            saveToSettings();
            populateTree();
            tree->setCurrentItem(tree->topLevelItem(idx - 1));
        }
    });

    QObject::connect(btnDown, &QPushButton::clicked, &dlg, [&]() {
        QTreeWidgetItem *cur = tree->currentItem();
        if(!cur) return;
        int idx = findIndexById(cur->data(0, Qt::UserRole).toString());
        if(idx >= 0 && idx + 1 < m_items.size()) {
            m_items.swapItemsAt(idx, idx + 1);
            saveToSettings();
            populateTree();
            tree->setCurrentItem(tree->topLevelItem(idx + 1));
        }
    });

    QObject::connect(btnImportCrt, &QPushButton::clicked, &dlg, [&]() {
        if(importFromCrtButtonBar(&dlg)) {
            loadFromSettings();
            populateTree();
        }
    });

    QObject::connect(btnReset, &QPushButton::clicked, &dlg, [&]() {
        QMessageBox::StandardButton ans = QKxMessageBox::warning(
            &dlg, tr("Confirm"), tr("Reset quick commands to built-in defaults?"), QMessageBox::Ok | QMessageBox::No);
        if(ans == QMessageBox::Ok) {
            seedDefaultCommands();
            saveToSettings();
            populateTree();
        }
    });

    QObject::connect(btnClose, &QPushButton::clicked, &dlg, &QDialog::accept);

    dlg.exec();
    refreshGroups();
    rebuildButtons();
}

bool QWoQuickCommandBar::importFromCrtButtonBar(QWidget *parent)
{
    const QString lastDir = QWoSetting::value("quickCommandBar/lastImportPath").toString();
    const QString filePath = QFileDialog::getOpenFileName(
        parent,
        tr("Import SecureCRT Button Bar"),
        lastDir,
        tr("SecureCRT Button Bar (*.ini);;All Files (*.*)"));
    if(filePath.isEmpty()) {
        return false;
    }
    QWoSetting::setValue("quickCommandBar/lastImportPath", QFileInfo(filePath).absolutePath());

    CrtButtonBarParseResult parsed = CrtButtonBarParser::parseFile(filePath);
    if(!parsed.ok) {
        QKxMessageBox::warning(parent, tr("Import Failed"),
                               tr("Failed to read file:\n%1").arg(parsed.errorMessage));
        return false;
    }
    if(parsed.buttons.isEmpty()) {
        QString msg = tr("No supported Send String (SEND) quick commands were found in:\n%1").arg(filePath);
        if(parsed.skippedNonSend > 0) {
            msg += tr("\n\n(%1 non-command button(s) such as MENU/RUN/SCRIPT were skipped.)").arg(parsed.skippedNonSend);
        }
        QKxMessageBox::information(parent, tr("Import SecureCRT Button Bar"), msg);
        return false;
    }

    QMap<QString, int> groupCounts;
    for(const CrtParsedButton &b : parsed.buttons) {
        groupCounts[b.group] += 1;
    }

    QDialog dlg(parent);
    dlg.setWindowTitle(tr("Import SecureCRT Button Bar"));
    dlg.setWindowFlags(dlg.windowFlags() & ~Qt::WindowContextHelpButtonHint);
    dlg.resize(460, 360);

    QVBoxLayout *vlay = new QVBoxLayout(&dlg);
    vlay->setContentsMargins(14, 12, 14, 12);
    vlay->setSpacing(10);

    QString summary = tr("Found %1 quick command(s) in %2 group(s) from \"%3\".")
                          .arg(parsed.buttons.size())
                          .arg(parsed.groups.size())
                          .arg(QFileInfo(filePath).fileName());
    if(parsed.skippedNonSend > 0) {
        summary += tr("\n(%1 non-command button(s) skipped)").arg(parsed.skippedNonSend);
    }
    QLabel *lblSummary = new QLabel(summary, &dlg);
    lblSummary->setWordWrap(true);
    vlay->addWidget(lblSummary);

    QTreeWidget *grpTree = new QTreeWidget(&dlg);
    grpTree->setColumnCount(2);
    grpTree->setHeaderLabels(QStringList() << tr("Button Bar Group") << tr("Commands"));
    grpTree->setRootIsDecorated(false);
    grpTree->setSelectionMode(QAbstractItemView::NoSelection);
    grpTree->setColumnWidth(0, 300);
    grpTree->header()->setStretchLastSection(true);
    for(const QString &grp : parsed.groups) {
        QTreeWidgetItem *row = new QTreeWidgetItem(grpTree);
        row->setFlags(row->flags() | Qt::ItemIsUserCheckable);
        row->setCheckState(0, Qt::Checked);
        row->setText(0, grp);
        row->setText(1, QString::number(groupCounts.value(grp, 0)));
    }
    vlay->addWidget(grpTree, 1);

    if(parsed.groups.size() > 1) {
        QHBoxLayout *selRow = new QHBoxLayout();
        QPushButton *btnAll = new QPushButton(tr("Select All"), &dlg);
        QPushButton *btnNone = new QPushButton(tr("Deselect All"), &dlg);
        selRow->addWidget(btnAll);
        selRow->addWidget(btnNone);
        selRow->addStretch(1);
        vlay->addLayout(selRow);
        QObject::connect(btnAll, &QPushButton::clicked, &dlg, [=]() {
            for(int i = 0; i < grpTree->topLevelItemCount(); ++i) {
                grpTree->topLevelItem(i)->setCheckState(0, Qt::Checked);
            }
        });
        QObject::connect(btnNone, &QPushButton::clicked, &dlg, [=]() {
            for(int i = 0; i < grpTree->topLevelItemCount(); ++i) {
                grpTree->topLevelItem(i)->setCheckState(0, Qt::Unchecked);
            }
        });
    }

    QGroupBox *grpMode = new QGroupBox(tr("Import Mode"), &dlg);
    QVBoxLayout *modeLay = new QVBoxLayout(grpMode);
    QRadioButton *radAppend = new QRadioButton(tr("Append to existing quick commands (skip duplicates)"), grpMode);
    QRadioButton *radReplace = new QRadioButton(tr("Replace all existing quick commands"), grpMode);
    radAppend->setChecked(true);
    modeLay->addWidget(radAppend);
    modeLay->addWidget(radReplace);
    vlay->addWidget(grpMode);

    QDialogButtonBox *box = new QDialogButtonBox(&dlg);
    QPushButton *btnImport = box->addButton(tr("Import"), QDialogButtonBox::AcceptRole);
    box->addButton(tr("Cancel"), QDialogButtonBox::RejectRole);
    btnImport->setDefault(true);
    vlay->addWidget(box);

    QObject::connect(box, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    QObject::connect(box, &QDialogButtonBox::accepted, &dlg, [&]() {
        bool anyChecked = false;
        for(int i = 0; i < grpTree->topLevelItemCount(); ++i) {
            if(grpTree->topLevelItem(i)->checkState(0) == Qt::Checked) {
                anyChecked = true;
                break;
            }
        }
        if(!anyChecked) {
            QKxMessageBox::warning(&dlg, tr("Import SecureCRT Button Bar"),
                                   tr("Please select at least one group to import."));
            return;
        }
        dlg.accept();
    });

    if(dlg.exec() != QDialog::Accepted) {
        return false;
    }

    QSet<QString> selectedGroups;
    for(int i = 0; i < grpTree->topLevelItemCount(); ++i) {
        QTreeWidgetItem *row = grpTree->topLevelItem(i);
        if(row->checkState(0) == Qt::Checked) {
            selectedGroups.insert(row->text(0));
        }
    }

    QList<QuickCommandItem> existingItems;
    const bool replaceAll = radReplace->isChecked();
    if(!replaceAll) {
        bool initialized = QWoSetting::value(kQuickCmdInitializedKey, false).toBool();
        if(initialized) {
            const QVariantList list = QWoSetting::value(kQuickCmdItemsKey).toList();
            for(const QVariant &v : list) {
                QuickCommandItem it = QuickCommandItem::fromVariantMap(v.toMap());
                if(!it.label.isEmpty() || !it.command.isEmpty()) {
                    existingItems.append(it);
                }
            }
        }
    }

    auto makeDedupKey = [](const QuickCommandItem &it) -> QString {
        return it.group + QChar(0x1F) + it.label + QChar(0x1F) + it.command + QChar(0x1F) + (it.appendEnter ? QLatin1Char('1') : QLatin1Char('0'));
    };

    QHash<QString, int> seenKeyToIdx;
    for(int i = 0; i < existingItems.size(); ++i) {
        seenKeyToIdx.insert(makeDedupKey(existingItems.at(i)), i);
    }

    int addedCount = 0;
    int duplicateCount = 0;
    for(const CrtParsedButton &b : parsed.buttons) {
        if(!selectedGroups.contains(b.group)) {
            continue;
        }
        QuickCommandItem it;
        it.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        it.label = b.label;
        it.command = b.command;
        it.group = b.group;
        it.color = b.color;
        it.appendEnter = b.appendEnter;
        it.sendToAllPanes = false;
        it.parseEscapes = b.parseEscapes;
        it.crtEscapes = b.crtEscapes;

        const QString key = makeDedupKey(it);
        if(!replaceAll && seenKeyToIdx.contains(key)) {
            const int existingIdx = seenKeyToIdx.value(key);
            if(existingIdx >= 0 && existingIdx < existingItems.size()
               && !existingItems[existingIdx].crtEscapes && it.crtEscapes) {
                // Upgrade previously imported SecureCRT buttons so inline \p/octal semantics are restored on re-import.
                existingItems[existingIdx].crtEscapes = true;
                addedCount++;
                continue;
            }
            duplicateCount++;
            continue;
        }
        seenKeyToIdx.insert(key, existingItems.size());
        existingItems.append(it);
        addedCount++;
    }

    QVariantList saveList;
    saveList.reserve(existingItems.size());
    for(const QuickCommandItem &it : existingItems) {
        saveList.append(it.toVariantMap());
    }
    QWoSetting::setValue(kQuickCmdInitializedKey, true);
    QWoSetting::setValue(kQuickCmdItemsKey, saveList);
    if(replaceAll) {
        QWoSetting::setValue(kQuickCmdGroupKey, QStringLiteral("All"));
        QWoSetting::setValue(kQuickCmdSessionGroupsKey, QVariantMap());
    }

    QString doneMsg = tr("Successfully imported %1 quick command(s).").arg(addedCount);
    if(duplicateCount > 0) {
        doneMsg += tr("\n(%1 duplicate(s) skipped)").arg(duplicateCount);
    }
    QKxMessageBox::information(parent, tr("Import Complete"), doneMsg);
    return addedCount > 0 || replaceAll;
}
