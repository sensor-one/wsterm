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

#include <qkxtermwidget.h>
#include "qwocommandhistory.h"

#include <QPointer>

class QMenu;
class QWoTermMask;
class QWoPasswordInput;
class QWoTermWidgetImpl;
class QSplitter;
class QLabel;

class QWoTermWidget;
class QWoLoadingWidget;
class QWoTermAutoCompletePopup;
class QTimer;
class QKxBackgroundImageRender;
class QWoShowerWidget;

class QWoTermCreator
{
public:
    virtual QWoTermWidget *create(const QString& title, QWidget *parent) = 0;
protected:
};

template <class T>
class QWoTermCreatorT : public QWoTermCreator
{
public:
    virtual QWoTermWidget *create(const QString& title, QWidget *parent){
        return new T(title, parent);
    }
};

class QWoTermWidget : public QKxTermWidget
{
    Q_OBJECT
public:
    enum ETermType {
        ETTRemoteTarget,
        ETTLocalShell,
        ETTSerialPort,
        ETTConsole
    };

    enum ERightKeyMode {
        ERKM_NotDefined,
        ERKM_Copy,
        ERKM_CopyPaste,
        ERKM_DirectPaste
    };

    enum EConnectionState {
        ECS_None = 0,
        ECS_Connecting,
        ECS_Connected,
        ECS_Disconnected
    };

public:
    explicit QWoTermWidget(const QString& target, int gid, ETermType ttype, QWidget *parent=nullptr);
    virtual ~QWoTermWidget();

    static QWoTermWidget *lastFocusTermWidget();
    static QList<QPointer<QWoTermWidget>> termsAll();

    void setImplementWidget(QWoShowerWidget* impl);
    QWoShowerWidget *implementWidget();

    void closeAndDelete();

    void splitWidget(const QString& target, int gid, bool vertical);
    bool attachWidget(QWoTermWidget *w, bool vertical);
    void detachWidget();

    ETermType termType() const;

    void triggerPropertyCheck();

    QString target() const;
    int gid() const;
    bool isLocalShell();
    virtual EConnectionState connectionState() const {
        return ECS_None;
    }
    quint64 connectionGeneration() const {
        return m_connectionGeneration;
    }

    void showLoading(bool on);
    void reloadProperty();
    void applyGlobalInputPreferences();
    void zoomIn();
    void zoomOut();
    void resetZoom();
    int zoomPercent() const;

    QString currentTextCodec() const;
    QFont currentTerminalFont() const;
    void applySessionCodec(const QString &codec, bool persist = true);
    void applySessionFont(const QString &family, int pointSize, bool persist = true);

    bool hasHistoryFile() const;
    QString historyFilePath() const;
    void outputHistoryToFile();
    void stopOutputHistoryFile();

public slots:
    void openSessionOptions(int initialCategory = -1);
    void copyAllToClipboard();
signals:
    void aboutToClose(QCloseEvent* event);

protected:
    virtual void closeEvent(QCloseEvent *event);
    virtual void resizeEvent(QResizeEvent *event);
    virtual bool event(QEvent* ev);
    // for close safely.
    virtual QList<QString> collectUnsafeCloseMessage() = 0;
protected:
    void initDefault();
    Q_INVOKABLE void initCustom();
    bool handleRightClickAction(QContextMenuEvent *ev);
    void notifyConnectionStateChanged();
    void bumpConnectionGeneration();
    void notifyOutputActivity();
    void appendSeparatePaneActions(QMenu *menu, bool persistentMenu);
    void syncSeparatePaneActions();
protected slots:
    void onResetTermSize();
    void onCleanHistory();
    void onOutputHistoryToFile();
    void onStopOutputHistoryFile();
    void onFloatThisTab();
    void onMovePaneToSeparateTab();
    void onSeparateAllPanesToTabs();
    void onTimeoutToSelectCopy();
    void onAutoCompleteTimeout();
    bool onAutoCompleteAccepted(const QString &command, bool execute);
private:
    void resetProperty(QVariantMap data, bool force=false);
    void captureCurrentCommandLine();
    void hideAutoCompletePopup();

    QWoTermWidgetImpl *findTermImpl();
    Q_INVOKABLE void addToTermImpl();
    void removeFromTermImpl();

    void onBroadcastMessage(int type, QVariant msg);
    bool handleWoEvent(QEvent *ev);
protected:
    virtual bool eventFilter(QObject *obj, QEvent *ev);
protected:
    friend class QWoTermWidgetImpl;
    QPointer<QWoShowerWidget> m_implementWidget;
    QPointer<QWoLoadingWidget> m_loading;
    QString m_target;
    int m_gid;
    bool m_bexit;
    ERightKeyMode m_rkeyMode;
    bool m_selectCopy;
    bool m_acEnabled;
    bool m_acPendingProbe;
    WoCommandHistoryUtil::AutoCompleteEchoTracker m_acEchoTracker;
    quint64 m_connectionGeneration;
    EConnectionState m_lastNotifiedConnState;
    QPointer<QTimer> m_acTimer;
    QPointer<QWoTermAutoCompletePopup> m_acPopup;
    QPointer<QAction> m_actSeparatePane;
    QPointer<QAction> m_actSeparateAllPanes;
    ETermType m_ttype;

    static QList<QPointer<QWoTermWidget>> m_gsTermsAll;
    static QPointer<QWoTermWidget> m_gsTermWidget;
    static QPointer<QKxBackgroundImageRender> m_bkImageRender;
};
