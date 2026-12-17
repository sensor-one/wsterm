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

#include <QWidget>
#include <QPointer>
#include <QStringList>
#include <QByteArray>

class QButtonGroup;
class QDoubleSpinBox;
class QSpinBox;
class QPlainTextEdit;
class QPushButton;
class QToolButton;
class QMenu;
class QLabel;
class QTimer;

class QWoCommandInputWidget : public QWidget
{
    Q_OBJECT
public:
    enum SendTarget {
        TargetCurrentTerminal = 0,
        TargetCurrentTabPanes = 1,
        TargetAllTabs = 2
    };

    explicit QWoCommandInputWidget(QWidget *parent = nullptr);
    virtual ~QWoCommandInputWidget();

    void focusEditor();
    SendTarget sendTarget() const;
    bool isSendingActive() const;
    void stopActiveSending();
    static QByteArray encodeForCodec(const QString& text, const QString& codecName);

signals:
    void sendCommandRequested(const QString& text, int targetMode, int *outSentCount);
    void sendRawBytesRequested(const QByteArray& rawBytes, int targetMode, int *outSentCount);
    void saveAsQuickCommandRequested(const QString& command, bool appendEnter, bool parseEscapes);
    void statusHintRequested(const QString& message, int durationMs);
    // Captures the current targets for a timed / line-by-line run (outCount = captured terminals)
    void lockTargetsRequested(int targetMode, int *outCount);
    void unlockTargetsRequested();
    void focusTerminalRequested();
    void closeRequested();

protected:
    bool eventFilter(QObject *obj, QEvent *ev) override;
    void hideEvent(QHideEvent *ev) override;

private slots:
    void onSendClicked();
    void onClearClicked();
    void onTargetButtonClicked(int id);
    void onFormatButtonClicked(int id);
    void onTimedSendToggled(bool checked);
    void onStopActiveClicked();
    void onTimedTick();
    void onLineDelayTick();
    void onStatusCountdownTick();
    void onHistoryMenuAboutToShow();
    void onOptionsMenuAboutToShow();

private:
    void buildUi();
    void loadSettings();
    void updateEditorHints();
    void updateBroadcastVisual();
    void updateRunningUi();
    enum DispatchOutcome {
        DispatchFailed = 0,
        DispatchCompletedSync = 1,
        DispatchRunningAsync = 2,
        DispatchHandledBySeq = 3
    };
    DispatchOutcome startSingleDispatch(const QString& raw, bool allowClearAfter, bool recordToHistory);
    bool dispatchNextLineChunk();
    void finishCurrentIteration(bool succeeded);
    void recordHistory(const QString& text);
    void lockTargets();
    void unlockTargets();
    void saveTimedSettings();
    void navigateHistory(int delta);

private:
    QPointer<QButtonGroup> m_targetGroup;
    QPointer<QToolButton> m_btnTargetCurrent;
    QPointer<QToolButton> m_btnTargetTab;
    QPointer<QToolButton> m_btnTargetAll;

    QPointer<QButtonGroup> m_formatGroup;
    QPointer<QToolButton> m_btnModeText;
    QPointer<QToolButton> m_btnModeHex;

    QPointer<QDoubleSpinBox> m_spinIntervalSec;
    QPointer<QSpinBox> m_spinRepeatCount;
    QPointer<QToolButton> m_btnTimedSend;

    QPointer<QToolButton> m_btnHistory;
    QPointer<QMenu> m_historyMenu;
    QPointer<QToolButton> m_btnClear;
    QPointer<QToolButton> m_btnOptions;
    QPointer<QMenu> m_optionsMenu;
    QPointer<QPushButton> m_btnSend;
    QPointer<QToolButton> m_btnClose;

    QPointer<QWidget> m_statusBanner;
    QPointer<QLabel> m_lblStatusBanner;
    QPointer<QToolButton> m_btnStopActive;
    QPointer<QPlainTextEdit> m_editor;

    // Persisted preferences
    SendTarget m_targetMode;
    bool m_hexMode;
    QString m_sendKeyMode;
    bool m_appendEnter;
    bool m_clearAfterSend;
    bool m_parseEscapes;
    QString m_lineEnding;
    int m_lineDelayMs;

    // Active timed / line-by-line send state
    QPointer<QTimer> m_timedTimer;
    QPointer<QTimer> m_lineDelayTimer;
    QPointer<QTimer> m_countdownTimer;
    bool m_timedActive;
    QString m_timedSnapshot;
    int m_timedIntervalMs;
    int m_timedMaxCount;
    int m_timedSentCount;
    qint64 m_nextSendEpochMs;

    bool m_lineSeqActive;
    bool m_targetsLocked;
    QStringList m_pendingLineChunks;
    int m_pendingLineIndex;
    bool m_pendingClearAfterSeq;
    QString m_pendingHistoryRaw;

    QStringList m_history;
    int m_historyIndex;
    QString m_draftBackup;
};
