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

class QComboBox;
class QCheckBox;
class QPlainTextEdit;
class QPushButton;
class QToolButton;
class QMenu;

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
    static QByteArray encodeForCodec(const QString& text, const QString& codecName);

signals:
    void sendCommandRequested(const QString& text, int targetMode, int *outSentCount);
    void focusTerminalRequested();
    void closeRequested();

protected:
    bool eventFilter(QObject *obj, QEvent *ev) override;

private slots:
    void onSendClicked();
    void onClearClicked();
    void onTargetChanged(int index);
    void onSendModeChanged(int index);
    void onHistoryMenuAboutToShow();

private:
    void buildUi();
    void loadSettings();
    void updateEditorHints();
    void updateBroadcastVisual();
    void recordHistory(const QString& text);
    void navigateHistory(int delta);

private:
    QPointer<QComboBox> m_comboTarget;
    QPointer<QComboBox> m_comboSendMode;
    QPointer<QCheckBox> m_chkAppendEnter;
    QPointer<QCheckBox> m_chkClearAfterSend;
    QPointer<QToolButton> m_btnHistory;
    QPointer<QMenu> m_historyMenu;
    QPointer<QToolButton> m_btnClear;
    QPointer<QPushButton> m_btnSend;
    QPointer<QToolButton> m_btnClose;
    QPointer<QPlainTextEdit> m_editor;

    QStringList m_history;
    int m_historyIndex;
    QString m_draftBackup;
};
