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
#include <QFrame>
#include <QButtonGroup>
#include <QDoubleSpinBox>
#include <QSpinBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QToolButton>
#include <QLabel>
#include <QMenu>
#include <QAction>
#include <QInputDialog>
#include <QKeyEvent>
#include <QHideEvent>
#include <QFontDatabase>
#include <QIcon>
#include <QTextCursor>
#include <QTimer>
#include <QDateTime>
#include <QStyle>

namespace {

static const char *kCmdInputTargetKey      = "commandInput/target";
static const char *kCmdInputHexModeKey     = "commandInput/hexMode";
static const char *kCmdInputSendModeKey    = "commandInput/sendMode";
static const char *kCmdInputAppendEnterKey = "commandInput/appendEnter";
static const char *kCmdInputClearAfterKey  = "commandInput/clearAfterSend";
static const char *kCmdInputParseEscKey    = "commandInput/parseEscapes";
static const char *kCmdInputLineEndingKey  = "commandInput/lineEnding";
static const char *kCmdInputLineDelayKey   = "commandInput/lineDelayMs";
static const char *kCmdInputIntervalSecKey = "commandInput/intervalSec";
static const char *kCmdInputRepeatCountKey = "commandInput/repeatCount";
static const char *kCmdInputHistoryKey     = "commandInput/history";
static const int   kCmdInputMaxHistory     = 30;

} // namespace

QWoCommandInputWidget::QWoCommandInputWidget(QWidget *parent)
    : QWidget(parent)
    , m_targetMode(TargetCurrentTerminal)
    , m_hexMode(false)
    , m_sendKeyMode(QStringLiteral("ctrlEnter"))
    , m_appendEnter(true)
    , m_clearAfterSend(true)
    , m_parseEscapes(false)
    , m_lineEnding(QStringLiteral("cr"))
    , m_lineDelayMs(0)
    , m_timedActive(false)
    , m_timedIntervalMs(5000)
    , m_timedMaxCount(0)
    , m_timedSentCount(0)
    , m_nextSendEpochMs(0)
    , m_lineSeqActive(false)
    , m_targetsLocked(false)
    , m_pendingLineIndex(0)
    , m_pendingClearAfterSeq(false)
    , m_historyIndex(-1)
{
    setObjectName(QStringLiteral("commandInputPanel"));
    setAttribute(Qt::WA_StyledBackground, true);
    setMinimumHeight(82);

    m_timedTimer = new QTimer(this);
    m_timedTimer->setSingleShot(true);
    QObject::connect(m_timedTimer, SIGNAL(timeout()), this, SLOT(onTimedTick()));

    m_lineDelayTimer = new QTimer(this);
    m_lineDelayTimer->setSingleShot(true);
    QObject::connect(m_lineDelayTimer, SIGNAL(timeout()), this, SLOT(onLineDelayTick()));

    m_countdownTimer = new QTimer(this);
    m_countdownTimer->setInterval(200);
    QObject::connect(m_countdownTimer, SIGNAL(timeout()), this, SLOT(onStatusCountdownTick()));

    buildUi();
    loadSettings();
}

QWoCommandInputWidget::~QWoCommandInputWidget()
{
}

void QWoCommandInputWidget::buildUi()
{
    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(6, 5, 6, 5);
    root->setSpacing(5);

    QWidget *header = new QWidget(this);
    header->setObjectName(QStringLiteral("commandInputHeader"));
    QHBoxLayout *hlay = new QHBoxLayout(header);
    hlay->setContentsMargins(0, 0, 0, 0);
    hlay->setSpacing(6);

    auto makeSegButton = [](QWidget *p, const QString &text, const QString &tip, const QString &posTag) -> QToolButton* {
        QToolButton *b = new QToolButton(p);
        b->setObjectName(QStringLiteral("commandInputSegBtn"));
        b->setProperty("segPos", posTag);
        b->setText(text);
        b->setToolTip(tip);
        b->setCheckable(true);
        b->setAutoRaise(false);
        b->setFixedHeight(26);
        b->setCursor(Qt::PointingHandCursor);
        return b;
    };

    // 1. Segmented Target Scope selector (replaces cramped combobox)
    QFrame *targetFrame = new QFrame(header);
    targetFrame->setObjectName(QStringLiteral("commandInputSegGroup"));
    QHBoxLayout *targetLay = new QHBoxLayout(targetFrame);
    targetLay->setContentsMargins(0, 0, 0, 0);
    targetLay->setSpacing(0);

    m_btnTargetCurrent = makeSegButton(targetFrame, tr("Current"), tr("Send to current active terminal"), QStringLiteral("left"));
    m_btnTargetTab = makeSegButton(targetFrame, tr("Tab Panes"), tr("Send to all split panes in current tab"), QStringLiteral("mid"));
    m_btnTargetAll = makeSegButton(targetFrame, tr("All Tabs"), tr("Broadcast to all open terminal tabs"), QStringLiteral("right"));
    m_btnTargetTab->setProperty("scopeLevel", QStringLiteral("tab"));
    m_btnTargetAll->setProperty("scopeLevel", QStringLiteral("all"));

    m_targetGroup = new QButtonGroup(this);
    m_targetGroup->setExclusive(true);
    m_targetGroup->addButton(m_btnTargetCurrent, static_cast<int>(TargetCurrentTerminal));
    m_targetGroup->addButton(m_btnTargetTab, static_cast<int>(TargetCurrentTabPanes));
    m_targetGroup->addButton(m_btnTargetAll, static_cast<int>(TargetAllTabs));
    targetLay->addWidget(m_btnTargetCurrent);
    targetLay->addWidget(m_btnTargetTab);
    targetLay->addWidget(m_btnTargetAll);
    hlay->addWidget(targetFrame);

    // 2. Segmented Text / Hex format toggle
    QFrame *fmtFrame = new QFrame(header);
    fmtFrame->setObjectName(QStringLiteral("commandInputSegGroup"));
    QHBoxLayout *fmtLay = new QHBoxLayout(fmtFrame);
    fmtLay->setContentsMargins(0, 0, 0, 0);
    fmtLay->setSpacing(0);

    m_btnModeText = makeSegButton(fmtFrame, tr("Text"), tr("Send command as text"), QStringLiteral("left"));
    m_btnModeHex = makeSegButton(fmtFrame, tr("Hex"), tr("Send raw hexadecimal bytes (e.g. 03 or AA 55 0D 0A)"), QStringLiteral("right"));

    m_formatGroup = new QButtonGroup(this);
    m_formatGroup->setExclusive(true);
    m_formatGroup->addButton(m_btnModeText, 0);
    m_formatGroup->addButton(m_btnModeHex, 1);
    fmtLay->addWidget(m_btnModeText);
    fmtLay->addWidget(m_btnModeHex);
    hlay->addWidget(fmtFrame);

    // 3. Timed / Periodic Send controls (interval + repeat count + start/stop toggle)
    QFrame *timedFrame = new QFrame(header);
    timedFrame->setObjectName(QStringLiteral("commandInputTimedGroup"));
    QHBoxLayout *timedLay = new QHBoxLayout(timedFrame);
    timedLay->setContentsMargins(4, 0, 0, 0);
    timedLay->setSpacing(4);

    m_spinIntervalSec = new QDoubleSpinBox(timedFrame);
    m_spinIntervalSec->setObjectName(QStringLiteral("commandInputSpin"));
    m_spinIntervalSec->setRange(0.1, 86400.0);
    m_spinIntervalSec->setSingleStep(1.0);
    m_spinIntervalSec->setDecimals(1);
    m_spinIntervalSec->setSuffix(QStringLiteral("s"));
    m_spinIntervalSec->setFixedHeight(26);
    m_spinIntervalSec->setMinimumWidth(64);
    m_spinIntervalSec->setToolTip(tr("Interval between repeated sends (seconds)"));

    m_spinRepeatCount = new QSpinBox(timedFrame);
    m_spinRepeatCount->setObjectName(QStringLiteral("commandInputSpin"));
    m_spinRepeatCount->setRange(0, 99999);
    m_spinRepeatCount->setPrefix(QStringLiteral("x"));
    m_spinRepeatCount->setSpecialValueText(QString::fromUtf8("\xE2\x88\x9E"));
    m_spinRepeatCount->setFixedHeight(26);
    m_spinRepeatCount->setMinimumWidth(52);
    m_spinRepeatCount->setToolTip(tr("Repeat count (0 = infinite)"));

    m_btnTimedSend = new QToolButton(timedFrame);
    m_btnTimedSend->setObjectName(QStringLiteral("commandInputTimedBtn"));
    m_btnTimedSend->setText(tr("Timed Send"));
    m_btnTimedSend->setToolTip(tr("Start or stop periodic timed sending"));
    m_btnTimedSend->setCheckable(true);
    m_btnTimedSend->setFixedHeight(26);
    m_btnTimedSend->setCursor(Qt::PointingHandCursor);

    timedLay->addWidget(m_spinIntervalSec);
    timedLay->addWidget(m_spinRepeatCount);
    timedLay->addWidget(m_btnTimedSend);
    hlay->addWidget(timedFrame);

    hlay->addStretch(1);

    // 4. Right actions (all comfortable 26px height)
    m_btnHistory = new QToolButton(header);
    m_btnHistory->setObjectName(QStringLiteral("commandInputActionBtn"));
    m_btnHistory->setIcon(QIcon("../private/skins/black/history.png"));
    m_btnHistory->setIconSize(QSize(13, 13));
    m_btnHistory->setText(tr("History"));
    m_btnHistory->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_btnHistory->setToolTip(tr("Recent sent commands (Alt+Up / Alt+Down in editor)"));
    m_btnHistory->setPopupMode(QToolButton::InstantPopup);
    m_btnHistory->setFixedHeight(26);
    m_historyMenu = new QMenu(m_btnHistory);
    QObject::connect(m_historyMenu, SIGNAL(aboutToShow()), this, SLOT(onHistoryMenuAboutToShow()));
    m_btnHistory->setMenu(m_historyMenu);
    hlay->addWidget(m_btnHistory);

    m_btnClear = new QToolButton(header);
    m_btnClear->setObjectName(QStringLiteral("commandInputActionBtn"));
    m_btnClear->setText(tr("Clear"));
    m_btnClear->setToolTip(tr("Clear draft text"));
    m_btnClear->setFixedHeight(26);
    hlay->addWidget(m_btnClear);

    m_btnOptions = new QToolButton(header);
    m_btnOptions->setObjectName(QStringLiteral("commandInputActionBtn"));
    m_btnOptions->setIcon(QIcon("../private/skins/black/setting.png"));
    m_btnOptions->setIconSize(QSize(13, 13));
    m_btnOptions->setText(tr("Options"));
    m_btnOptions->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_btnOptions->setToolTip(tr("Configure send shortcut, line ending, line delay, escapes, and quick commands"));
    m_btnOptions->setPopupMode(QToolButton::InstantPopup);
    m_btnOptions->setFixedHeight(26);
    m_optionsMenu = new QMenu(m_btnOptions);
    QObject::connect(m_optionsMenu, SIGNAL(aboutToShow()), this, SLOT(onOptionsMenuAboutToShow()));
    m_btnOptions->setMenu(m_optionsMenu);
    hlay->addWidget(m_btnOptions);

    m_btnSend = new QPushButton(tr("Send"), header);
    m_btnSend->setObjectName(QStringLiteral("commandInputSendBtn"));
    m_btnSend->setFixedHeight(26);
    m_btnSend->setCursor(Qt::PointingHandCursor);
    hlay->addWidget(m_btnSend);

    m_btnClose = new QToolButton(header);
    m_btnClose->setObjectName(QStringLiteral("commandInputActionBtn"));
    m_btnClose->setIcon(QIcon("../private/skins/black/tabclose.png"));
    m_btnClose->setIconSize(QSize(12, 12));
    m_btnClose->setToolTip(tr("Hide Command Input Window"));
    m_btnClose->setFixedSize(26, 26);
    hlay->addWidget(m_btnClose);

    root->addWidget(header);

    // Active status banner (hidden unless timed send or multi-line delayed send is running)
    m_statusBanner = new QWidget(this);
    m_statusBanner->setObjectName(QStringLiteral("commandInputStatusBanner"));
    m_statusBanner->setVisible(false);
    QHBoxLayout *sbLay = new QHBoxLayout(m_statusBanner);
    sbLay->setContentsMargins(8, 3, 6, 3);
    sbLay->setSpacing(8);

    m_lblStatusBanner = new QLabel(m_statusBanner);
    m_lblStatusBanner->setObjectName(QStringLiteral("commandInputStatusLabel"));
    sbLay->addWidget(m_lblStatusBanner, 1);

    m_btnStopActive = new QToolButton(m_statusBanner);
    m_btnStopActive->setObjectName(QStringLiteral("commandInputStopBtn"));
    m_btnStopActive->setText(tr("Stop"));
    m_btnStopActive->setFixedHeight(20);
    m_btnStopActive->setCursor(Qt::PointingHandCursor);
    sbLay->addWidget(m_btnStopActive);
    root->addWidget(m_statusBanner);

    m_editor = new QPlainTextEdit(this);
    m_editor->setObjectName(QStringLiteral("commandInputEditor"));
    m_editor->setTabChangesFocus(false);
    m_editor->setLineWrapMode(QPlainTextEdit::WidgetWidth);
    QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    mono.setPointSize(10);
    m_editor->setFont(mono);
    m_editor->installEventFilter(this);
    root->addWidget(m_editor, 1);

    QObject::connect(m_targetGroup, SIGNAL(buttonClicked(int)), this, SLOT(onTargetButtonClicked(int)));
    QObject::connect(m_formatGroup, SIGNAL(buttonClicked(int)), this, SLOT(onFormatButtonClicked(int)));
    // Persist on editing finished (and when a timed run starts) instead of on every keystroke
    QObject::connect(m_spinIntervalSec, &QAbstractSpinBox::editingFinished, this, [this]() {
        saveTimedSettings();
    });
    QObject::connect(m_spinRepeatCount, &QAbstractSpinBox::editingFinished, this, [this]() {
        saveTimedSettings();
    });
    QObject::connect(m_btnTimedSend, SIGNAL(toggled(bool)), this, SLOT(onTimedSendToggled(bool)));
    QObject::connect(m_btnStopActive, SIGNAL(clicked()), this, SLOT(onStopActiveClicked()));
    QObject::connect(m_btnClear, SIGNAL(clicked()), this, SLOT(onClearClicked()));
    QObject::connect(m_btnSend, SIGNAL(clicked()), this, SLOT(onSendClicked()));
    QObject::connect(m_btnClose, SIGNAL(clicked()), this, SIGNAL(closeRequested()));
}

void QWoCommandInputWidget::loadSettings()
{
    int targetVal = QWoSetting::value(kCmdInputTargetKey, static_cast<int>(TargetCurrentTerminal)).toInt();
    if(targetVal < TargetCurrentTerminal || targetVal > TargetAllTabs) {
        targetVal = TargetCurrentTerminal;
    }
    m_targetMode = static_cast<SendTarget>(targetVal);
    if(QAbstractButton *tb = m_targetGroup->button(targetVal)) {
        tb->setChecked(true);
    }

    m_hexMode = QWoSetting::value(kCmdInputHexModeKey, false).toBool();
    if(QAbstractButton *fb = m_formatGroup->button(m_hexMode ? 1 : 0)) {
        fb->setChecked(true);
    }

    m_sendKeyMode = QWoSetting::value(kCmdInputSendModeKey, QStringLiteral("ctrlEnter")).toString();
    if(m_sendKeyMode != QLatin1String("enter")) {
        m_sendKeyMode = QStringLiteral("ctrlEnter");
    }
    m_appendEnter = QWoSetting::value(kCmdInputAppendEnterKey, true).toBool();
    m_clearAfterSend = QWoSetting::value(kCmdInputClearAfterKey, true).toBool();
    m_parseEscapes = QWoSetting::value(kCmdInputParseEscKey, false).toBool();
    m_lineEnding = QWoSetting::value(kCmdInputLineEndingKey, QStringLiteral("cr")).toString();
    if(m_lineEnding != QLatin1String("lf") && m_lineEnding != QLatin1String("crlf")) {
        m_lineEnding = QStringLiteral("cr");
    }
    m_lineDelayMs = qBound(0, QWoSetting::value(kCmdInputLineDelayKey, 0).toInt(), 60000);

    m_spinIntervalSec->blockSignals(true);
    m_spinIntervalSec->setValue(qBound(0.1, QWoSetting::value(kCmdInputIntervalSecKey, 5.0).toDouble(), 86400.0));
    m_spinIntervalSec->blockSignals(false);

    m_spinRepeatCount->blockSignals(true);
    m_spinRepeatCount->setValue(qBound(0, QWoSetting::value(kCmdInputRepeatCountKey, 0).toInt(), 99999));
    m_spinRepeatCount->blockSignals(false);

    m_history = QWoSetting::value(kCmdInputHistoryKey).toStringList();
    while(m_history.size() > kCmdInputMaxHistory) {
        m_history.removeLast();
    }

    updateEditorHints();
    updateBroadcastVisual();
    updateRunningUi();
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
    return m_targetMode;
}

bool QWoCommandInputWidget::isSendingActive() const
{
    return m_timedActive || m_lineSeqActive;
}

void QWoCommandInputWidget::stopActiveSending()
{
    if(m_timedTimer && m_timedTimer->isActive()) {
        m_timedTimer->stop();
    }
    if(m_lineDelayTimer && m_lineDelayTimer->isActive()) {
        m_lineDelayTimer->stop();
    }
    if(m_countdownTimer && m_countdownTimer->isActive()) {
        m_countdownTimer->stop();
    }
    m_timedActive = false;
    m_timedSnapshot.clear();
    m_timedSentCount = 0;
    m_nextSendEpochMs = 0;

    m_lineSeqActive = false;
    m_pendingLineChunks.clear();
    m_pendingLineIndex = 0;
    m_pendingClearAfterSeq = false;
    m_pendingHistoryRaw.clear();

    unlockTargets();
    updateRunningUi();
}

void QWoCommandInputWidget::lockTargets()
{
    unlockTargets();
    int count = 0;
    emit lockTargetsRequested(static_cast<int>(m_targetMode), &count);
    // When nothing could be captured, fall back to normal resolution so the usual
    // "not connected / ambiguous pane" feedback is shown and the run stops.
    m_targetsLocked = (count > 0);
}

void QWoCommandInputWidget::unlockTargets()
{
    if(m_targetsLocked) {
        m_targetsLocked = false;
        emit unlockTargetsRequested();
    }
}

void QWoCommandInputWidget::saveTimedSettings()
{
    if(m_spinIntervalSec) {
        QWoSetting::setValue(kCmdInputIntervalSecKey, m_spinIntervalSec->value());
    }
    if(m_spinRepeatCount) {
        QWoSetting::setValue(kCmdInputRepeatCountKey, m_spinRepeatCount->value());
    }
}

bool QWoCommandInputWidget::eventFilter(QObject *obj, QEvent *ev)
{
    if(obj == m_editor && ev->type() == QEvent::KeyPress) {
        QKeyEvent *ke = static_cast<QKeyEvent*>(ev);
        const int key = ke->key();
        const Qt::KeyboardModifiers mods = ke->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier | Qt::AltModifier | Qt::MetaModifier);

        if(key == Qt::Key_Escape && mods == Qt::NoModifier) {
            if(isSendingActive()) {
                stopActiveSending();
                return true;
            }
            emit focusTerminalRequested();
            return true;
        }

        if((key == Qt::Key_Up || key == Qt::Key_Down) && mods == Qt::AltModifier && !isSendingActive()) {
            navigateHistory(key == Qt::Key_Up ? 1 : -1);
            return true;
        }

        if((key == Qt::Key_Return || key == Qt::Key_Enter) && !isSendingActive()) {
            const bool enterSends = (m_sendKeyMode == QLatin1String("enter"));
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

void QWoCommandInputWidget::hideEvent(QHideEvent *ev)
{
    // Spontaneous hide comes from the window system (e.g. minimizing the main window);
    // keep timed sending running in that case and only stop when the panel itself is hidden.
    if(!ev->spontaneous() && isSendingActive()) {
        stopActiveSending();
    }
    QWidget::hideEvent(ev);
}

QByteArray QWoCommandInputWidget::encodeForCodec(const QString &text, const QString &codecName)
{
    return WoCommandDispatch::encodeForCodec(text, codecName);
}

QWoCommandInputWidget::DispatchOutcome QWoCommandInputWidget::startSingleDispatch(const QString &raw, bool allowClearAfter, bool recordToHistory)
{
    if(raw.isEmpty()) {
        return DispatchFailed;
    }

    const int targetMode = static_cast<int>(m_targetMode);
    if(m_hexMode) {
        QByteArray rawBytes;
        QString errMsg;
        if(!WoCommandDispatch::parseHexString(raw, &rawBytes, &errMsg)) {
            emit statusHintRequested(tr("Invalid Hex input: %1").arg(errMsg), 3000);
            return DispatchFailed;
        }
        int sentCount = 0;
        emit sendRawBytesRequested(rawBytes, targetMode, &sentCount);
        if(sentCount > 0) {
            if(recordToHistory) {
                recordHistory(raw);
            }
            if(allowClearAfter && m_clearAfterSend && m_editor) {
                m_editor->clear();
            }
            m_historyIndex = -1;
            m_draftBackup.clear();
            return DispatchCompletedSync;
        }
        return DispatchFailed;
    }

    const bool useLineDelay = (m_lineDelayMs > 0);
    const QStringList chunks = WoCommandDispatch::prepareCommandChunks(
        raw, m_appendEnter, m_lineEnding, m_parseEscapes, useLineDelay);
    if(chunks.isEmpty()) {
        return DispatchFailed;
    }

    if(chunks.size() == 1) {
        int sentCount = 0;
        emit sendCommandRequested(chunks.first(), targetMode, &sentCount);
        if(sentCount > 0) {
            if(recordToHistory) {
                recordHistory(raw);
            }
            if(allowClearAfter && m_clearAfterSend && m_editor) {
                m_editor->clear();
            }
            m_historyIndex = -1;
            m_draftBackup.clear();
            return DispatchCompletedSync;
        }
        return DispatchFailed;
    }

    // Multi-line delayed dispatch: defer history recording until first chunk actually succeeds
    if(!m_timedActive) {
        lockTargets();
    }
    m_lineSeqActive = true;
    m_pendingLineChunks = chunks;
    m_pendingLineIndex = 0;
    m_pendingClearAfterSeq = allowClearAfter && m_clearAfterSend;
    m_pendingHistoryRaw = recordToHistory ? raw : QString();
    updateRunningUi();
    dispatchNextLineChunk();
    return m_lineSeqActive ? DispatchRunningAsync : DispatchHandledBySeq;
}

bool QWoCommandInputWidget::dispatchNextLineChunk()
{
    if(!m_lineSeqActive || m_pendingLineIndex >= m_pendingLineChunks.size()) {
        finishCurrentIteration(true);
        return true;
    }

    const QString chunk = m_pendingLineChunks.at(m_pendingLineIndex);
    int sentCount = 0;
    emit sendCommandRequested(chunk, static_cast<int>(m_targetMode), &sentCount);
    if(sentCount <= 0) {
        finishCurrentIteration(false);
        return false;
    }

    if(m_pendingLineIndex == 0 && !m_pendingHistoryRaw.isEmpty()) {
        recordHistory(m_pendingHistoryRaw);
        m_pendingHistoryRaw.clear();
    }

    ++m_pendingLineIndex;
    updateRunningUi();

    if(m_pendingLineIndex >= m_pendingLineChunks.size()) {
        finishCurrentIteration(true);
        return true;
    }
    if(m_lineDelayTimer) {
        m_lineDelayTimer->start(m_lineDelayMs);
    }
    return true;
}

void QWoCommandInputWidget::finishCurrentIteration(bool succeeded)
{
    const bool clearAfter = m_pendingClearAfterSeq;
    m_lineSeqActive = false;
    m_pendingLineChunks.clear();
    m_pendingLineIndex = 0;
    m_pendingClearAfterSeq = false;
    m_pendingHistoryRaw.clear();

    if(!succeeded) {
        if(m_timedActive) {
            stopActiveSending();
            emit statusHintRequested(tr("Timed send stopped because no connected terminal accepted the command"), 3000);
            return;
        }
        unlockTargets();
        updateRunningUi();
        return;
    }

    if(!m_timedActive) {
        unlockTargets();
        if(clearAfter && m_editor) {
            m_editor->clear();
            m_historyIndex = -1;
            m_draftBackup.clear();
        }
        updateRunningUi();
        return;
    }

    ++m_timedSentCount;
    if(m_timedMaxCount > 0 && m_timedSentCount >= m_timedMaxCount) {
        const int totalDone = m_timedSentCount;
        stopActiveSending();
        emit statusHintRequested(tr("Timed send finished (%1 / %1)").arg(totalDone), 2500);
        return;
    }

    m_nextSendEpochMs = QDateTime::currentMSecsSinceEpoch() + m_timedIntervalMs;
    if(m_timedTimer) {
        m_timedTimer->start(m_timedIntervalMs);
    }
    if(m_countdownTimer && !m_countdownTimer->isActive()) {
        m_countdownTimer->start();
    }
    updateRunningUi();
}

void QWoCommandInputWidget::onSendClicked()
{
    if(m_editor == nullptr) {
        return;
    }
    if(isSendingActive()) {
        stopActiveSending();
        return;
    }
    const QString raw = m_editor->toPlainText();
    if(raw.isEmpty()) {
        m_editor->setFocus();
        return;
    }
    startSingleDispatch(raw, true, true);
    m_editor->setFocus();
}

void QWoCommandInputWidget::onClearClicked()
{
    if(isSendingActive()) {
        stopActiveSending();
    }
    if(m_editor) {
        m_editor->clear();
        m_historyIndex = -1;
        m_draftBackup.clear();
        m_editor->setFocus();
    }
}

void QWoCommandInputWidget::onTargetButtonClicked(int id)
{
    if(isSendingActive()) {
        stopActiveSending();
    }
    if(id >= TargetCurrentTerminal && id <= TargetAllTabs) {
        m_targetMode = static_cast<SendTarget>(id);
        QWoSetting::setValue(kCmdInputTargetKey, id);
        updateBroadcastVisual();
    }
}

void QWoCommandInputWidget::onFormatButtonClicked(int id)
{
    if(isSendingActive()) {
        stopActiveSending();
    }
    m_hexMode = (id == 1);
    QWoSetting::setValue(kCmdInputHexModeKey, m_hexMode);
    updateEditorHints();
}

void QWoCommandInputWidget::onTimedSendToggled(bool checked)
{
    if(!checked) {
        stopActiveSending();
        return;
    }
    if(m_editor == nullptr) {
        stopActiveSending();
        return;
    }
    const QString raw = m_editor->toPlainText();
    if(raw.isEmpty()) {
        m_btnTimedSend->blockSignals(true);
        m_btnTimedSend->setChecked(false);
        m_btnTimedSend->blockSignals(false);
        emit statusHintRequested(tr("Enter a command before starting timed send"), 2500);
        m_editor->setFocus();
        return;
    }
    if(m_hexMode) {
        QByteArray checkBytes;
        QString errMsg;
        if(!WoCommandDispatch::parseHexString(raw, &checkBytes, &errMsg)) {
            m_btnTimedSend->blockSignals(true);
            m_btnTimedSend->setChecked(false);
            m_btnTimedSend->blockSignals(false);
            emit statusHintRequested(tr("Invalid Hex input: %1").arg(errMsg), 3000);
            m_editor->setFocus();
            return;
        }
    }

    if(isSendingActive()) {
        stopActiveSending();
    }

    m_timedActive = true;
    m_timedSnapshot = raw;
    m_timedIntervalMs = qMax(100, static_cast<int>(m_spinIntervalSec->value() * 1000.0 + 0.5));
    m_timedMaxCount = m_spinRepeatCount->value();
    m_timedSentCount = 0;
    m_nextSendEpochMs = 0;
    saveTimedSettings();
    lockTargets();
    updateRunningUi();

    // Send first iteration immediately (recording history only if a target accepts it);
    // finishCurrentIteration schedules subsequent ticks
    const DispatchOutcome outcome = startSingleDispatch(m_timedSnapshot, false, true);
    if(outcome == DispatchCompletedSync || outcome == DispatchFailed) {
        finishCurrentIteration(outcome == DispatchCompletedSync);
    }
}

void QWoCommandInputWidget::onStopActiveClicked()
{
    stopActiveSending();
    focusEditor();
}

void QWoCommandInputWidget::onTimedTick()
{
    if(!m_timedActive) {
        return;
    }
    const DispatchOutcome outcome = startSingleDispatch(m_timedSnapshot, false, false);
    if(outcome == DispatchCompletedSync || outcome == DispatchFailed) {
        finishCurrentIteration(outcome == DispatchCompletedSync);
    }
}

void QWoCommandInputWidget::onLineDelayTick()
{
    if(!m_lineSeqActive) {
        return;
    }
    dispatchNextLineChunk();
}

void QWoCommandInputWidget::onStatusCountdownTick()
{
    if(!isSendingActive()) {
        if(m_countdownTimer) {
            m_countdownTimer->stop();
        }
        return;
    }
    updateRunningUi();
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
        preview.replace(QLatin1Char('&'), QStringLiteral("&&"));
        QAction *act = m_historyMenu->addAction(preview);
        QObject::connect(act, &QAction::triggered, this, [this, fullCmd]() {
            if(isSendingActive()) {
                stopActiveSending();
            }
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

void QWoCommandInputWidget::onOptionsMenuAboutToShow()
{
    if(m_optionsMenu == nullptr) {
        return;
    }
    m_optionsMenu->clear();

    // Send shortcut mode
    QMenu *shortcutMenu = m_optionsMenu->addMenu(tr("Send Shortcut"));
    QAction *actCtrlEnter = shortcutMenu->addAction(tr("Ctrl+Enter to send (Enter for new line)"));
    actCtrlEnter->setCheckable(true);
    actCtrlEnter->setChecked(m_sendKeyMode != QLatin1String("enter"));
    QObject::connect(actCtrlEnter, &QAction::triggered, this, [this]() {
        m_sendKeyMode = QStringLiteral("ctrlEnter");
        QWoSetting::setValue(kCmdInputSendModeKey, m_sendKeyMode);
        updateEditorHints();
    });
    QAction *actEnter = shortcutMenu->addAction(tr("Enter to send (Shift+Enter for new line)"));
    actEnter->setCheckable(true);
    actEnter->setChecked(m_sendKeyMode == QLatin1String("enter"));
    QObject::connect(actEnter, &QAction::triggered, this, [this]() {
        m_sendKeyMode = QStringLiteral("enter");
        QWoSetting::setValue(kCmdInputSendModeKey, m_sendKeyMode);
        updateEditorHints();
    });

    m_optionsMenu->addSeparator();

    QAction *actAppendEnter = m_optionsMenu->addAction(tr("Append Enter"));
    actAppendEnter->setCheckable(true);
    actAppendEnter->setChecked(m_appendEnter);
    actAppendEnter->setEnabled(!m_hexMode);
    QObject::connect(actAppendEnter, &QAction::triggered, this, [this](bool checked) {
        m_appendEnter = checked;
        QWoSetting::setValue(kCmdInputAppendEnterKey, m_appendEnter);
    });

    QAction *actClearAfter = m_optionsMenu->addAction(tr("Clear After Send"));
    actClearAfter->setCheckable(true);
    actClearAfter->setChecked(m_clearAfterSend);
    QObject::connect(actClearAfter, &QAction::triggered, this, [this](bool checked) {
        m_clearAfterSend = checked;
        QWoSetting::setValue(kCmdInputClearAfterKey, m_clearAfterSend);
    });

    QAction *actEscapes = m_optionsMenu->addAction(tr("Parse Escape Sequences (\\r, \\n, \\t, \\e, \\x00-\\x7F)"));
    actEscapes->setCheckable(true);
    actEscapes->setChecked(m_parseEscapes);
    actEscapes->setEnabled(!m_hexMode);
    QObject::connect(actEscapes, &QAction::triggered, this, [this](bool checked) {
        m_parseEscapes = checked;
        QWoSetting::setValue(kCmdInputParseEscKey, m_parseEscapes);
        updateEditorHints();
    });

    // Line ending submenu
    QMenu *eolMenu = m_optionsMenu->addMenu(tr("Line Ending"));
    eolMenu->setEnabled(!m_hexMode);
    struct EolOpt { const char *key; const char *label; };
    const EolOpt eols[] = {
        { "cr",   QT_TR_NOOP("CR (\\r) - Default") },
        { "lf",   QT_TR_NOOP("LF (\\n)") },
        { "crlf", QT_TR_NOOP("CRLF (\\r\\n)") }
    };
    for(int i = 0; i < 3; ++i) {
        QString key = QString::fromLatin1(eols[i].key);
        QAction *a = eolMenu->addAction(tr(eols[i].label));
        a->setCheckable(true);
        a->setChecked(m_lineEnding == key);
        QObject::connect(a, &QAction::triggered, this, [this, key]() {
            m_lineEnding = key;
            QWoSetting::setValue(kCmdInputLineEndingKey, m_lineEnding);
        });
    }

    // Line-by-line delay submenu
    QMenu *delayMenu = m_optionsMenu->addMenu(
        m_lineDelayMs > 0 ? tr("Line Delay (%1 ms)").arg(m_lineDelayMs) : tr("Line Delay (Off)"));
    delayMenu->setEnabled(!m_hexMode);
    const int presets[] = { 0, 100, 200, 500, 1000, 2000 };
    bool matchedPreset = false;
    for(int i = 0; i < static_cast<int>(sizeof(presets) / sizeof(presets[0])); ++i) {
        int ms = presets[i];
        QString lbl = (ms == 0) ? tr("Off (send all at once)") : tr("%1 ms per line").arg(ms);
        QAction *a = delayMenu->addAction(lbl);
        a->setCheckable(true);
        if(m_lineDelayMs == ms) {
            a->setChecked(true);
            matchedPreset = true;
        }
        QObject::connect(a, &QAction::triggered, this, [this, ms]() {
            m_lineDelayMs = ms;
            QWoSetting::setValue(kCmdInputLineDelayKey, m_lineDelayMs);
            updateEditorHints();
        });
    }
    delayMenu->addSeparator();
    QAction *actCustomDelay = delayMenu->addAction(tr("Custom Delay..."));
    actCustomDelay->setCheckable(true);
    actCustomDelay->setChecked(!matchedPreset && m_lineDelayMs > 0);
    QObject::connect(actCustomDelay, &QAction::triggered, this, [this]() {
        bool ok = false;
        int val = QInputDialog::getInt(this, tr("Line-by-Line Delay"),
                                       tr("Delay between lines (milliseconds, 0 = off):"),
                                       m_lineDelayMs, 0, 60000, 50, &ok);
        if(ok) {
            m_lineDelayMs = val;
            QWoSetting::setValue(kCmdInputLineDelayKey, m_lineDelayMs);
            updateEditorHints();
        }
    });

    m_optionsMenu->addSeparator();
    QAction *actSaveQuick = m_optionsMenu->addAction(QIcon("../private/skins/black/add2.png"),
                                                     tr("Save Draft as Quick Command..."));
    const QString draft = m_editor ? m_editor->toPlainText() : QString();
    actSaveQuick->setEnabled(!m_hexMode && !draft.trimmed().isEmpty());
    QObject::connect(actSaveQuick, &QAction::triggered, this, [this]() {
        if(m_editor) {
            const QString txt = m_editor->toPlainText();
            if(!txt.trimmed().isEmpty()) {
                emit saveAsQuickCommandRequested(txt, m_appendEnter, m_parseEscapes);
            }
        }
    });
}

void QWoCommandInputWidget::updateEditorHints()
{
    if(m_editor == nullptr || m_btnSend == nullptr) {
        return;
    }
    const bool enterSends = (m_sendKeyMode == QLatin1String("enter"));
    if(m_hexMode) {
        m_editor->setPlaceholderText(
            enterSends
                ? tr("Hex bytes (e.g. 03 or AA 55 01 0D 0A) - press Enter to send, Esc to return")
                : tr("Hex bytes (e.g. 03 or AA 55 01 0D 0A) - press Ctrl+Enter to send, Esc to return"));
    }else{
        QString extra;
        if(m_lineDelayMs > 0) {
            extra += tr(" [Line delay: %1ms]").arg(m_lineDelayMs);
        }
        if(m_parseEscapes) {
            extra += tr(" [Escapes ON]");
        }
        m_editor->setPlaceholderText(
            (enterSends
                 ? tr("Draft command here - press Enter to send, Shift+Enter for new line, Esc to return to terminal")
                 : tr("Draft command(s) here - press Ctrl+Enter to send, Enter for new line, Esc to return to terminal"))
            + extra);
    }
    m_btnSend->setToolTip(
        enterSends ? tr("Send command to target terminal (Enter)")
                   : tr("Send command to target terminal (Ctrl+Enter)"));
}

void QWoCommandInputWidget::updateBroadcastVisual()
{
    if(m_editor == nullptr) {
        return;
    }
    QString mode = QStringLiteral("single");
    if(m_targetMode == TargetCurrentTabPanes) {
        mode = QStringLiteral("tab");
    }else if(m_targetMode == TargetAllTabs) {
        mode = QStringLiteral("all");
    }
    m_editor->setProperty("broadcastMode", mode);
    m_editor->style()->unpolish(m_editor);
    m_editor->style()->polish(m_editor);
    m_editor->update();
}

void QWoCommandInputWidget::updateRunningUi()
{
    const bool active = isSendingActive();
    if(m_editor) {
        m_editor->setReadOnly(active);
    }
    if(m_spinIntervalSec) {
        m_spinIntervalSec->setEnabled(!m_timedActive);
    }
    if(m_spinRepeatCount) {
        m_spinRepeatCount->setEnabled(!m_timedActive);
    }
    if(m_btnTimedSend) {
        m_btnTimedSend->blockSignals(true);
        m_btnTimedSend->setChecked(m_timedActive);
        m_btnTimedSend->setText(m_timedActive ? tr("Stop Timed") : tr("Timed Send"));
        m_btnTimedSend->blockSignals(false);
    }
    if(m_btnSend) {
        m_btnSend->setText(active ? tr("Stop") : tr("Send"));
    }
    if(m_statusBanner && m_lblStatusBanner) {
        m_statusBanner->setVisible(active);
        if(active) {
            QString msg;
            if(m_timedActive) {
                QString countStr = (m_timedMaxCount > 0)
                    ? QStringLiteral("%1 / %2").arg(m_timedSentCount).arg(m_timedMaxCount)
                    : QString::number(m_timedSentCount);
                if(m_lineSeqActive) {
                    msg = tr("Timed send running (%1 sent) - sending line %2 / %3...")
                              .arg(countStr)
                              .arg(m_pendingLineIndex + 1)
                              .arg(m_pendingLineChunks.size());
                }else{
                    qint64 remMs = qMax<qint64>(0, m_nextSendEpochMs - QDateTime::currentMSecsSinceEpoch());
                    msg = tr("Timed send running (%1 sent) - next in %2s")
                              .arg(countStr, QString::number(remMs / 1000.0, 'f', 1));
                }
            }else if(m_lineSeqActive) {
                msg = tr("Sending line %1 / %2 (delay %3 ms)...")
                          .arg(m_pendingLineIndex + 1)
                          .arg(m_pendingLineChunks.size())
                          .arg(m_lineDelayMs);
            }
            m_lblStatusBanner->setText(msg);
        }
    }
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
