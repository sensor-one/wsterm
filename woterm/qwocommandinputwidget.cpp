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

#include "qwocommandinputwidget.h"
#include "qwocommanddispatch.h"
#include "qwosetting.h"

#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QComboBox>
#include <QCheckBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QToolButton>
#include <QMenu>
#include <QAction>
#include <QKeyEvent>
#include <QFontDatabase>
#include <QIcon>
#include <QTextCursor>
#include <QTextCodec>
#include <QStyle>

namespace {

static const char *kCmdInputTargetKey     = "commandInput/target";
static const char *kCmdInputSendModeKey   = "commandInput/sendMode";
static const char *kCmdInputAppendEnterKey = "commandInput/appendEnter";
static const char *kCmdInputClearAfterKey = "commandInput/clearAfterSend";
static const char *kCmdInputHistoryKey    = "commandInput/history";
static const int   kCmdInputMaxHistory    = 30;

} // namespace

QWoCommandInputWidget::QWoCommandInputWidget(QWidget *parent)
    : QWidget(parent)
    , m_historyIndex(-1)
{
    setObjectName(QStringLiteral("commandInputPanel"));
    setAttribute(Qt::WA_StyledBackground, true);
    setMinimumHeight(68);
    buildUi();
    loadSettings();
}

QWoCommandInputWidget::~QWoCommandInputWidget()
{
}

void QWoCommandInputWidget::buildUi()
{
    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(6, 4, 6, 4);
    root->setSpacing(4);

    QWidget *header = new QWidget(this);
    header->setObjectName(QStringLiteral("commandInputHeader"));
    QHBoxLayout *hlay = new QHBoxLayout(header);
    hlay->setContentsMargins(0, 0, 0, 0);
    hlay->setSpacing(6);

    m_comboTarget = new QComboBox(header);
    m_comboTarget->setObjectName(QStringLiteral("commandInputCombo"));
    m_comboTarget->addItem(tr("Current Terminal"), static_cast<int>(TargetCurrentTerminal));
    m_comboTarget->addItem(tr("Current Tab (All Panes)"), static_cast<int>(TargetCurrentTabPanes));
    m_comboTarget->addItem(tr("All Open Tabs"), static_cast<int>(TargetAllTabs));
    m_comboTarget->setToolTip(tr("Choose which terminal(s) receive the command"));
    m_comboTarget->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    hlay->addWidget(m_comboTarget);

    m_comboSendMode = new QComboBox(header);
    m_comboSendMode->setObjectName(QStringLiteral("commandInputCombo"));
    m_comboSendMode->addItem(tr("Ctrl+Enter: Send"), QStringLiteral("ctrlEnter"));
    m_comboSendMode->addItem(tr("Enter: Send"), QStringLiteral("enter"));
    m_comboSendMode->setToolTip(tr("Choose shortcut to send command from the draft box"));
    m_comboSendMode->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    hlay->addWidget(m_comboSendMode);

    m_chkAppendEnter = new QCheckBox(tr("Append Enter"), header);
    m_chkAppendEnter->setObjectName(QStringLiteral("commandInputCheck"));
    m_chkAppendEnter->setToolTip(tr("Automatically append a carriage return (Enter) when sending"));
    hlay->addWidget(m_chkAppendEnter);

    m_chkClearAfterSend = new QCheckBox(tr("Clear After Send"), header);
    m_chkClearAfterSend->setObjectName(QStringLiteral("commandInputCheck"));
    m_chkClearAfterSend->setToolTip(tr("Clear the draft box after sending"));
    hlay->addWidget(m_chkClearAfterSend);

    hlay->addStretch(1);

    m_btnHistory = new QToolButton(header);
    m_btnHistory->setObjectName(QStringLiteral("commandInputActionBtn"));
    m_btnHistory->setIcon(QIcon("../private/skins/black/history.png"));
    m_btnHistory->setIconSize(QSize(13, 13));
    m_btnHistory->setText(tr("History"));
    m_btnHistory->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_btnHistory->setToolTip(tr("Recent sent commands (Alt+Up / Alt+Down in editor)"));
    m_btnHistory->setPopupMode(QToolButton::InstantPopup);
    m_btnHistory->setFixedHeight(22);
    m_historyMenu = new QMenu(m_btnHistory);
    QObject::connect(m_historyMenu, SIGNAL(aboutToShow()), this, SLOT(onHistoryMenuAboutToShow()));
    m_btnHistory->setMenu(m_historyMenu);
    hlay->addWidget(m_btnHistory);

    m_btnClear = new QToolButton(header);
    m_btnClear->setObjectName(QStringLiteral("commandInputActionBtn"));
    m_btnClear->setText(tr("Clear"));
    m_btnClear->setToolTip(tr("Clear draft text"));
    m_btnClear->setFixedHeight(22);
    hlay->addWidget(m_btnClear);

    m_btnSend = new QPushButton(tr("Send"), header);
    m_btnSend->setObjectName(QStringLiteral("commandInputSendBtn"));
    m_btnSend->setFixedHeight(22);
    m_btnSend->setCursor(Qt::PointingHandCursor);
    hlay->addWidget(m_btnSend);

    m_btnClose = new QToolButton(header);
    m_btnClose->setObjectName(QStringLiteral("commandInputActionBtn"));
    m_btnClose->setIcon(QIcon("../private/skins/black/tabclose.png"));
    m_btnClose->setIconSize(QSize(12, 12));
    m_btnClose->setToolTip(tr("Hide Command Input Window"));
    m_btnClose->setFixedSize(22, 22);
    hlay->addWidget(m_btnClose);

    root->addWidget(header);

    m_editor = new QPlainTextEdit(this);
    m_editor->setObjectName(QStringLiteral("commandInputEditor"));
    m_editor->setTabChangesFocus(false);
    m_editor->setLineWrapMode(QPlainTextEdit::WidgetWidth);
    QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    mono.setPointSize(10);
    m_editor->setFont(mono);
    m_editor->installEventFilter(this);
    root->addWidget(m_editor, 1);

    QObject::connect(m_comboTarget, SIGNAL(currentIndexChanged(int)), this, SLOT(onTargetChanged(int)));
    QObject::connect(m_comboSendMode, SIGNAL(currentIndexChanged(int)), this, SLOT(onSendModeChanged(int)));
    QObject::connect(m_chkAppendEnter, &QCheckBox::toggled, this, [](bool checked) {
        QWoSetting::setValue(kCmdInputAppendEnterKey, checked);
    });
    QObject::connect(m_chkClearAfterSend, &QCheckBox::toggled, this, [](bool checked) {
        QWoSetting::setValue(kCmdInputClearAfterKey, checked);
    });
    QObject::connect(m_btnClear, SIGNAL(clicked()), this, SLOT(onClearClicked()));
    QObject::connect(m_btnSend, SIGNAL(clicked()), this, SLOT(onSendClicked()));
    QObject::connect(m_btnClose, SIGNAL(clicked()), this, SIGNAL(closeRequested()));
}

void QWoCommandInputWidget::loadSettings()
{
    int targetVal = QWoSetting::value(kCmdInputTargetKey, static_cast<int>(TargetCurrentTerminal)).toInt();
    int targetIdx = m_comboTarget->findData(targetVal);
    if(targetIdx < 0) {
        targetIdx = 0;
    }
    m_comboTarget->blockSignals(true);
    m_comboTarget->setCurrentIndex(targetIdx);
    m_comboTarget->blockSignals(false);

    QString sendMode = QWoSetting::value(kCmdInputSendModeKey, QStringLiteral("ctrlEnter")).toString();
    int modeIdx = m_comboSendMode->findData(sendMode);
    if(modeIdx < 0) {
        modeIdx = 0;
    }
    m_comboSendMode->blockSignals(true);
    m_comboSendMode->setCurrentIndex(modeIdx);
    m_comboSendMode->blockSignals(false);

    m_chkAppendEnter->blockSignals(true);
    m_chkAppendEnter->setChecked(QWoSetting::value(kCmdInputAppendEnterKey, true).toBool());
    m_chkAppendEnter->blockSignals(false);

    m_chkClearAfterSend->blockSignals(true);
    m_chkClearAfterSend->setChecked(QWoSetting::value(kCmdInputClearAfterKey, true).toBool());
    m_chkClearAfterSend->blockSignals(false);

    m_history = QWoSetting::value(kCmdInputHistoryKey).toStringList();
    while(m_history.size() > kCmdInputMaxHistory) {
        m_history.removeLast();
    }

    updateEditorHints();
    updateBroadcastVisual();
}

void QWoCommandInputWidget::focusEditor()
{
    if(m_editor) {
        m_editor->setFocus();
        QTextCursor cur = m_editor->textCursor();
        cur.movePosition(QTextCursor::End);
        m_editor->setTextCursor(cur);
    }
}

QWoCommandInputWidget::SendTarget QWoCommandInputWidget::sendTarget() const
{
    if(m_comboTarget) {
        return static_cast<SendTarget>(m_comboTarget->currentData().toInt());
    }
    return TargetCurrentTerminal;
}

bool QWoCommandInputWidget::eventFilter(QObject *obj, QEvent *ev)
{
    if(obj == m_editor && ev->type() == QEvent::KeyPress) {
        QKeyEvent *ke = static_cast<QKeyEvent*>(ev);
        const int key = ke->key();
        const Qt::KeyboardModifiers mods = ke->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier | Qt::AltModifier | Qt::MetaModifier);

        if(key == Qt::Key_Escape && mods == Qt::NoModifier) {
            emit focusTerminalRequested();
            return true;
        }

        if((key == Qt::Key_Up || key == Qt::Key_Down) && mods == Qt::AltModifier) {
            navigateHistory(key == Qt::Key_Up ? 1 : -1);
            return true;
        }

        if(key == Qt::Key_Return || key == Qt::Key_Enter) {
            const bool enterSends = (m_comboSendMode && m_comboSendMode->currentData().toString() == QLatin1String("enter"));
            if(enterSends) {
                if(mods == Qt::NoModifier) {
                    onSendClicked();
                    return true;
                }
                if(mods == Qt::ShiftModifier || mods == Qt::ControlModifier) {
                    m_editor->insertPlainText(QStringLiteral("\n"));
                    return true;
                }
            }else{
                if(mods == Qt::ControlModifier) {
                    onSendClicked();
                    return true;
                }
            }
        }
    }
    return QWidget::eventFilter(obj, ev);
}

QByteArray QWoCommandInputWidget::encodeForCodec(const QString &text, const QString &codecName)
{
    return WoCommandDispatch::encodeForCodec(text, codecName);
}

void QWoCommandInputWidget::onSendClicked()
{
    if(m_editor == nullptr) {
        return;
    }
    QString raw = m_editor->toPlainText();
    if(raw.isEmpty()) {
        m_editor->setFocus();
        return;
    }

    QString normalized = raw;
    normalized.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    normalized.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    const bool appendEnter = (m_chkAppendEnter != nullptr && m_chkAppendEnter->isChecked());
    normalized.replace(QLatin1Char('\n'), QLatin1Char('\r'));
    if(appendEnter && !normalized.endsWith(QLatin1Char('\r'))) {
        normalized.append(QLatin1Char('\r'));
    }

    const int targetMode = static_cast<int>(sendTarget());
    int sentCount = 0;
    emit sendCommandRequested(normalized, targetMode, &sentCount);

    // Only clear editor and record history when at least one live terminal actually accepted the command.
    if(sentCount > 0) {
        recordHistory(raw);
        if(m_chkClearAfterSend && m_chkClearAfterSend->isChecked()) {
            m_editor->clear();
        }
        m_historyIndex = -1;
        m_draftBackup.clear();
    }
    m_editor->setFocus();
}

void QWoCommandInputWidget::onClearClicked()
{
    if(m_editor) {
        m_editor->clear();
        m_historyIndex = -1;
        m_draftBackup.clear();
        m_editor->setFocus();
    }
}

void QWoCommandInputWidget::onTargetChanged(int index)
{
    Q_UNUSED(index);
    QWoSetting::setValue(kCmdInputTargetKey, static_cast<int>(sendTarget()));
    updateBroadcastVisual();
}

void QWoCommandInputWidget::onSendModeChanged(int index)
{
    Q_UNUSED(index);
    if(m_comboSendMode) {
        QWoSetting::setValue(kCmdInputSendModeKey, m_comboSendMode->currentData().toString());
    }
    updateEditorHints();
}

void QWoCommandInputWidget::onHistoryMenuAboutToShow()
{
    if(m_historyMenu == nullptr) {
        return;
    }
    m_historyMenu->clear();
    if(m_history.isEmpty()) {
        QAction *emptyAct = m_historyMenu->addAction(tr("No command history yet"));
        emptyAct->setEnabled(false);
        return;
    }
    for(int i = 0; i < m_history.size(); ++i) {
        const QString fullCmd = m_history.at(i);
        QString preview = fullCmd;
        const QString nlMarker = QString::fromUtf8(" \xE2\x86\xB5 ");
        preview.replace(QStringLiteral("\r\n"), nlMarker);
        preview.replace(QLatin1Char('\n'), nlMarker);
        preview.replace(QLatin1Char('\r'), nlMarker);
        if(preview.length() > 72) {
            preview = preview.left(69) + QStringLiteral("...");
        }
        // Escape '&' so Qt does not render it as a menu mnemonic
        preview.replace(QLatin1Char('&'), QStringLiteral("&&"));
        QAction *act = m_historyMenu->addAction(preview);
        QObject::connect(act, &QAction::triggered, this, [this, fullCmd]() {
            if(m_editor) {
                m_editor->setPlainText(fullCmd);
                m_historyIndex = -1;
                focusEditor();
            }
        });
    }
    m_historyMenu->addSeparator();
    m_historyMenu->addAction(tr("Clear History"), this, [this]() {
        m_history.clear();
        m_historyIndex = -1;
        QWoSetting::setValue(kCmdInputHistoryKey, m_history);
    });
}

void QWoCommandInputWidget::updateEditorHints()
{
    if(m_editor == nullptr || m_btnSend == nullptr) {
        return;
    }
    const bool enterSends = (m_comboSendMode && m_comboSendMode->currentData().toString() == QLatin1String("enter"));
    if(enterSends) {
        m_editor->setPlaceholderText(tr("Draft command here - press Enter to send, Shift+Enter for new line, Esc to return to terminal"));
        m_btnSend->setToolTip(tr("Send command to target terminal (Enter)"));
    }else{
        m_editor->setPlaceholderText(tr("Draft command(s) here - press Ctrl+Enter to send, Enter for new line, Esc to return to terminal"));
        m_btnSend->setToolTip(tr("Send command to target terminal (Ctrl+Enter)"));
    }
}

void QWoCommandInputWidget::updateBroadcastVisual()
{
    if(m_editor == nullptr) {
        return;
    }
    const SendTarget t = sendTarget();
    QString mode = QStringLiteral("single");
    if(t == TargetCurrentTabPanes) {
        mode = QStringLiteral("tab");
    }else if(t == TargetAllTabs) {
        mode = QStringLiteral("all");
    }
    m_editor->setProperty("broadcastMode", mode);
    m_editor->style()->unpolish(m_editor);
    m_editor->style()->polish(m_editor);
    m_editor->update();
}

void QWoCommandInputWidget::recordHistory(const QString &text)
{
    if(text.trimmed().isEmpty()) {
        return;
    }
    m_history.removeAll(text);
    m_history.prepend(text);
    while(m_history.size() > kCmdInputMaxHistory) {
        m_history.removeLast();
    }
    QWoSetting::setValue(kCmdInputHistoryKey, m_history);
}

void QWoCommandInputWidget::navigateHistory(int delta)
{
    if(m_editor == nullptr || m_history.isEmpty()) {
        return;
    }
    if(m_historyIndex == -1) {
        if(delta <= 0) {
            return;
        }
        m_draftBackup = m_editor->toPlainText();
        m_historyIndex = 0;
    }else{
        int nextIdx = m_historyIndex + delta;
        if(nextIdx < 0) {
            m_historyIndex = -1;
            m_editor->setPlainText(m_draftBackup);
            focusEditor();
            return;
        }
        if(nextIdx >= m_history.size()) {
            return;
        }
        m_historyIndex = nextIdx;
    }
    m_editor->setPlainText(m_history.at(m_historyIndex));
    focusEditor();
}
