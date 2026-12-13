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
#include "qwosetting.h"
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
#include <QRegularExpression>
#include <QTextCursor>
#include <QTextBlock>

static const char *kQuickCmdInitializedKey = "quickCommandBar/initialized";
static const char *kQuickCmdItemsKey       = "quickCommandBar/items";
static const char *kQuickCmdGroupKey       = "quickCommandBar/group";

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
    return it;
}

static QByteArray decodeEscapedText(const QString &src)
{
    QByteArray out;
    QByteArray utf8 = src.toUtf8();
    int n = utf8.size();
    for(int i = 0; i < n; ++i) {
        char c = utf8.at(i);
        if(c == '\\' && i + 1 < n) {
            char next = utf8.at(i + 1);
            if(next == 'r') {
                out.append('\r');
                ++i;
                continue;
            }else if(next == 'n') {
                out.append('\r');
                ++i;
                continue;
            }else if(next == 't') {
                out.append('\t');
                ++i;
                continue;
            }else if(next == '\\') {
                out.append('\\');
                ++i;
                continue;
            }else if(next == 'x' && i + 3 < n) {
                bool ok = false;
                int val = QByteArray(utf8.constData() + i + 2, 2).toInt(&ok, 16);
                if(ok) {
                    out.append(static_cast<char>(val & 0xFF));
                    i += 3;
                    continue;
                }
            }
        }
        if(c == '\n') {
            out.append('\r');
        }else{
            out.append(c);
        }
    }
    return out;
}

static int parseDelayTokenMs(const QString &numStr, const QString &unitStr)
{
    bool ok = false;
    double val = numStr.toDouble(&ok);
    if(!ok || val <= 0.0) {
        return 0;
    }
    if(unitStr.compare(QStringLiteral("ms"), Qt::CaseInsensitive) == 0) {
        return qMax(0, qRound(val));
    }
    return qMax(0, qRound(val * 1000.0));
}

static bool matchStandaloneDelayLine(const QString &line, int *outMs)
{
    // Matches: @delay 2, @delay 1.5s, @delay 500ms, @sleep 3, @wait(2.5)
    static const QRegularExpression rx(
        QStringLiteral("^\\s*@(?:delay|sleep|wait)\\s*(?:\\(\\s*(\\d+(?:\\.\\d+)?)\\s*(ms|s)?\\s*\\)|(\\d+(?:\\.\\d+)?)\\s*(ms|s)?)\\s*$"),
        QRegularExpression::CaseInsensitiveOption);
    QRegularExpressionMatch m = rx.match(line);
    if(!m.hasMatch()) {
        return false;
    }
    QString num = !m.captured(1).isEmpty() ? m.captured(1) : m.captured(3);
    QString unit = !m.captured(1).isEmpty() ? m.captured(2) : m.captured(4);
    if(outMs) {
        *outMs = parseDelayTokenMs(num, unit);
    }
    return true;
}

static bool matchInlineDelayPrefix(const QString &line, int *outMs, QString *outRemainder)
{
    // Matches: @delay(2) cmd, @delay(1.5s) cmd, @sleep(500ms) cmd
    static const QRegularExpression rx(
        QStringLiteral("^\\s*@(?:delay|sleep|wait)\\s*\\(\\s*(\\d+(?:\\.\\d+)?)\\s*(ms|s)?\\s*\\)\\s*(.*)$"),
        QRegularExpression::CaseInsensitiveOption);
    QRegularExpressionMatch m = rx.match(line);
    if(!m.hasMatch()) {
        return false;
    }
    if(outMs) {
        *outMs = parseDelayTokenMs(m.captured(1), m.captured(2));
    }
    if(outRemainder) {
        *outRemainder = m.captured(3);
    }
    return true;
}

QByteArray QWoQuickCommandBar::buildPayload(const QuickCommandItem &item)
{
    QString cmd = item.command;
    cmd.replace("\r\n", "\n");
    QByteArray payload;
    if(item.parseEscapes) {
        payload = decodeEscapedText(cmd);
    }else{
        cmd.replace('\n', '\r');
        payload = cmd.toUtf8();
    }
    if(item.appendEnter) {
        if(payload.isEmpty() || !payload.endsWith('\r')) {
            payload.append('\r');
        }
    }
    return payload;
}

QList<QuickCommandStep> QWoQuickCommandBar::buildSteps(const QuickCommandItem &item)
{
    QList<QuickCommandStep> steps;
    QString normalized = item.command;
    normalized.replace("\r\n", "\n");
    QStringList lines = normalized.split('\n');

    bool anyDelay = false;
    for(int i = 0; i < lines.size(); ++i) {
        int ms = 0;
        QString rem;
        if(matchStandaloneDelayLine(lines.at(i), &ms) || matchInlineDelayPrefix(lines.at(i), &ms, &rem)) {
            anyDelay = true;
            break;
        }
    }

    if(!anyDelay) {
        QByteArray payload = buildPayload(item);
        if(!payload.isEmpty()) {
            steps.append(QuickCommandStep(0, payload));
        }
        return steps;
    }

    // Collect non-directive command lines with their pending delay
    struct PendingLine {
        int delayMs;
        QString text;
    };
    QList<PendingLine> cmdLines;
    int pendingDelayMs = 0;

    for(int i = 0; i < lines.size(); ++i) {
        const QString &rawLine = lines.at(i);
        int ms = 0;
        if(matchStandaloneDelayLine(rawLine, &ms)) {
            pendingDelayMs += ms;
            continue;
        }
        QString rem;
        if(matchInlineDelayPrefix(rawLine, &ms, &rem)) {
            pendingDelayMs += ms;
            PendingLine pl;
            pl.delayMs = pendingDelayMs;
            pl.text = rem;
            cmdLines.append(pl);
            pendingDelayMs = 0;
            continue;
        }
        PendingLine pl;
        pl.delayMs = pendingDelayMs;
        pl.text = rawLine;
        cmdLines.append(pl);
        pendingDelayMs = 0;
    }

    for(int i = 0; i < cmdLines.size(); ++i) {
        const PendingLine &pl = cmdLines.at(i);
        bool isLast = (i == cmdLines.size() - 1);
        QByteArray chunk = item.parseEscapes ? decodeEscapedText(pl.text) : pl.text.toUtf8();
        bool needCr = !isLast || item.appendEnter;
        if(needCr && !chunk.endsWith('\r')) {
            chunk.append('\r');
        }
        if(pl.delayMs == 0 && !steps.isEmpty()) {
            steps.last().payload.append(chunk);
        }else{
            steps.append(QuickCommandStep(pl.delayMs, chunk));
        }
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

QWoQuickCommandBar::QWoQuickCommandBar(QWidget *parent)
    : QWidget(parent)
    , m_currentGroup(QStringLiteral("All"))
{
    setObjectName("quickCommandBar");
    setFixedHeight(32);
    buildUi();
    reload();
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
    root->setContentsMargins(6, 3, 6, 3);
    root->setSpacing(4);

    m_comboGroup = new QComboBox(this);
    m_comboGroup->setObjectName("quickCmdGroupCombo");
    m_comboGroup->setFixedWidth(96);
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

    m_btnContainer = new QWidget(m_scrollArea);
    m_btnContainer->setObjectName("quickCmdContainer");
    m_btnLayout = new QHBoxLayout(m_btnContainer);
    m_btnLayout->setContentsMargins(0, 0, 0, 0);
    m_btnLayout->setSpacing(4);
    m_btnLayout->addStretch(1);
    m_scrollArea->setWidget(m_btnContainer);
    root->addWidget(m_scrollArea, 1);

    // Compact scroll left / right or direct add / manage / close buttons
    auto makeIconBtn = [&](const QString& iconPath, const QString& tip, const QString& objName) -> QToolButton* {
        QToolButton *b = new QToolButton(this);
        b->setObjectName(objName);
        b->setIcon(QIcon(iconPath));
        b->setIconSize(QSize(13, 13));
        b->setToolTip(tip);
        b->setFixedSize(24, 24);
        return b;
    };

    m_btnAdd = makeIconBtn("../private/skins/black/add2.png", tr("Add Custom Quick Command"), "quickCmdActionBtn");
    m_btnManage = makeIconBtn("../private/skins/black/setting.png", tr("Manage Quick Commands"), "quickCmdActionBtn");
    m_btnClose = makeIconBtn("../private/skins/black/tabclose.png", tr("Hide Quick Command Bar"), "quickCmdActionBtn");

    root->addWidget(m_btnAdd);
    root->addWidget(m_btnManage);
    root->addWidget(m_btnClose);

    QObject::connect(m_btnAdd, SIGNAL(clicked()), this, SLOT(openAddDialog()));
    QObject::connect(m_btnManage, SIGNAL(clicked()), this, SLOT(openManageDialog()));
    QObject::connect(m_btnClose, SIGNAL(clicked()), this, SIGNAL(closeRequested()));

    setContextMenuPolicy(Qt::CustomContextMenu);
    QObject::connect(this, &QWidget::customContextMenuRequested, this, [=](const QPoint& pos) {
        QMenu menu(this);
        menu.addAction(QIcon("../private/skins/black/add2.png"), tr("Add Quick Command..."), this, SLOT(openAddDialog()));
        menu.addAction(QIcon("../private/skins/black/setting.png"), tr("Manage Quick Commands..."), this, SLOT(openManageDialog()));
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
    m_currentGroup = QWoSetting::value(kQuickCmdGroupKey, QStringLiteral("All")).toString();
    if(m_currentGroup.isEmpty()) {
        m_currentGroup = QStringLiteral("All");
    }
}

void QWoQuickCommandBar::saveToSettings()
{
    QVariantList list;
    for(int i = 0; i < m_items.size(); ++i) {
        list.append(m_items.at(i).toVariantMap());
    }
    QWoSetting::setValue(kQuickCmdInitializedKey, true);
    QWoSetting::setValue(kQuickCmdItemsKey, list);
    QWoSetting::setValue(kQuickCmdGroupKey, m_currentGroup);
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

void QWoQuickCommandBar::rebuildButtons()
{
    if(m_btnLayout == nullptr) {
        return;
    }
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
        QToolButton *btn = new QToolButton(m_btnContainer);
        btn->setObjectName("quickCmdBtn");
        btn->setText(it.label.isEmpty() ? it.command.left(16) : it.label);
        btn->setProperty("quickCmdId", it.id);
        btn->setFixedHeight(23);
        btn->setContextMenuPolicy(Qt::CustomContextMenu);

        QString tip = it.command;
        if(hasDelayedSteps(it)) {
            tip += QStringLiteral("\n[Timed / Delayed Sequence]");
        }
        if(it.appendEnter) {
            tip += QStringLiteral("  [Enter]");
        }
        if(it.sendToAllPanes) {
            tip += QStringLiteral("  [All Panes]");
        }
        btn->setToolTip(tip);

        if(!it.color.isEmpty()) {
            btn->setStyleSheet(QString("QToolButton#quickCmdBtn { border-left: 3px solid %1; }").arg(it.color));
        }

        QString itemId = it.id;
        QObject::connect(btn, &QToolButton::clicked, this, [=]() {
            int pos = findIndexById(itemId);
            if(pos >= 0) {
                const QuickCommandItem &cur = m_items.at(pos);
                QList<QuickCommandStep> steps = buildSteps(cur);
                if(steps.size() == 1 && steps.first().delayMs == 0) {
                    emit sendCommandRequested(steps.first().payload, cur.sendToAllPanes);
                }else if(!steps.isEmpty()) {
                    emit sendCommandSequenceRequested(cur.label, steps, cur.sendToAllPanes);
                }
            }
        });
        QObject::connect(btn, SIGNAL(customContextMenuRequested(QPoint)), this, SLOT(onButtonContextMenu(QPoint)));

        m_btnLayout->addWidget(btn);
        ++visibleCount;
    }

    if(visibleCount == 0) {
        QLabel *emptyLbl = new QLabel(tr("Click '+' to add custom quick command buttons..."), m_btnContainer);
        emptyLbl->setObjectName("quickCmdEmptyHint");
        m_btnLayout->addWidget(emptyLbl);
    }
    m_btnLayout->addStretch(1);
}

void QWoQuickCommandBar::onGroupChanged(int index)
{
    if(m_comboGroup == nullptr || index < 0) {
        return;
    }
    m_currentGroup = m_comboGroup->itemData(index).toString();
    QWoSetting::setValue(kQuickCmdGroupKey, m_currentGroup);
    rebuildButtons();
}

void QWoQuickCommandBar::onButtonContextMenu(const QPoint &pos)
{
    QToolButton *btn = qobject_cast<QToolButton*>(sender());
    if(btn == nullptr) {
        return;
    }
    QString id = btn->property("quickCmdId").toString();
    int idx = findIndexById(id);
    if(idx < 0) {
        return;
    }

    QMenu menu(this);
    menu.addAction(QIcon("../private/skins/black/enter.png"), tr("Send Command"), this, [=]() {
        int p = findIndexById(id);
        if(p >= 0) {
            const QuickCommandItem &cur = m_items.at(p);
            QList<QuickCommandStep> steps = buildSteps(cur);
            if(steps.size() == 1 && steps.first().delayMs == 0) {
                emit sendCommandRequested(steps.first().payload, cur.sendToAllPanes);
            }else if(!steps.isEmpty()) {
                emit sendCommandSequenceRequested(cur.label, steps, cur.sendToAllPanes);
            }
        }
    });
    menu.addAction(QIcon("../private/skins/black/merge.png"), tr("Send to All Panes in Tab"), this, [=]() {
        int p = findIndexById(id);
        if(p >= 0) {
            const QuickCommandItem &cur = m_items.at(p);
            QList<QuickCommandStep> steps = buildSteps(cur);
            if(steps.size() == 1 && steps.first().delayMs == 0) {
                emit sendCommandRequested(steps.first().payload, true);
            }else if(!steps.isEmpty()) {
                emit sendCommandSequenceRequested(cur.label, steps, true);
            }
        }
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
            copy.label += QStringLiteral(" (Copy)");
            m_items.insert(p + 1, copy);
            saveToSettings();
            refreshGroups();
            rebuildButtons();
        }
    });
    if(idx > 0) {
        menu.addAction(tr("Move Left"), this, [=]() {
            int p = findIndexById(id);
            if(p > 0) {
                m_items.swapItemsAt(p, p - 1);
                saveToSettings();
                rebuildButtons();
            }
        });
    }
    if(idx + 1 < m_items.size()) {
        menu.addAction(tr("Move Right"), this, [=]() {
            int p = findIndexById(id);
            if(p >= 0 && p + 1 < m_items.size()) {
                m_items.swapItemsAt(p, p + 1);
                saveToSettings();
                rebuildButtons();
            }
        });
    }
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
    menu.exec(btn->mapToGlobal(pos));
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
    lblDelayHint->setStyleSheet("color: #8e949e; font-size: 11px;");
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
        if(matchInlineDelayPrefix(lineText, &existingMs, &remainder)) {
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

    vlay->addWidget(chkEnter);
    vlay->addWidget(chkAll);
    vlay->addWidget(chkEsc);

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
    return true;
}

void QWoQuickCommandBar::openAddDialog()
{
    QuickCommandItem it;
    it.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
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

    QHBoxLayout *btnRow = new QHBoxLayout();
    QPushButton *btnAdd = new QPushButton(QIcon("../private/skins/black/add2.png"), tr("Add"), &dlg);
    QPushButton *btnEdit = new QPushButton(QIcon("../private/skins/black/edit.png"), tr("Edit"), &dlg);
    QPushButton *btnDel = new QPushButton(QIcon("../private/skins/black/delete.png"), tr("Delete"), &dlg);
    QPushButton *btnUp = new QPushButton(tr("Up"), &dlg);
    QPushButton *btnDown = new QPushButton(tr("Down"), &dlg);
    QPushButton *btnReset = new QPushButton(tr("Reset Defaults"), &dlg);
    QPushButton *btnClose = new QPushButton(tr("Close"), &dlg);

    btnRow->addWidget(btnAdd);
    btnRow->addWidget(btnEdit);
    btnRow->addWidget(btnDel);
    btnRow->addWidget(btnUp);
    btnRow->addWidget(btnDown);
    btnRow->addStretch(1);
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
