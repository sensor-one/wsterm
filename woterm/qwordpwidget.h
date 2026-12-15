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

#include <QScrollArea>
#include <QPointer>
#include <QSize>


class QWoLoadingWidget;
class QWoTermMask;
class QRdpWidget;
class QTimer;
#ifdef FOSTERM_WIN_NATIVE_RDP
class QAxWidget;
#endif

class QWoRdpWidget : public QWidget
{
    Q_OBJECT
public:
    enum EConnectionState {
        ECS_Disconnected = 0,
        ECS_Connecting = 1,
        ECS_Connected = 2
    };

    explicit QWoRdpWidget(const QString& target, QWidget *parent=nullptr);
    ~QWoRdpWidget();

    bool smartResize() const;
    void setSmartResize(bool on);

    bool isConnected();
    EConnectionState connectionState() const;
    void stop();
    Q_INVOKABLE void reconnect();
signals:
    void aboutToClose(QCloseEvent* event);
    void connectionStateChanged();
private:
    void closeEvent(QCloseEvent *event);
    void resizeEvent(QResizeEvent *event);
    void showEvent(QShowEvent *event);
    bool focusNextPrevChild(bool next);
private slots:
    void onSessionReconnect();
    void onForceToCloseThisSession();
    void onFinished();

    void onConnectingArrived();
    void onConnectedArrived();
    void onDisconnectedArrived();
#ifdef FOSTERM_WIN_NATIVE_RDP
    void onWinRdpDisconnected(int discReason);
    void onApplyDynamicDisplayResize();
#endif

private:    
    Q_INVOKABLE void resizeRdpWidget();
    void setConnectionState(EConnectionState state);
#ifdef FOSTERM_WIN_NATIVE_RDP
    bool createWinRdpControl();
    void destroyWinRdpControl();
#endif
private:
    const QString m_target;
    QPointer<QScrollArea> m_area;
    QPointer<QRdpWidget> m_rdp;
#ifdef FOSTERM_WIN_NATIVE_RDP
    QPointer<QAxWidget> m_ax;
    QPointer<QTimer> m_resizeTimer;
    bool m_useWinNativeRdp;
    bool m_fixedDesktopSize;
    QSize m_desktopSize;
    QSize m_lastAppliedDisplaySize;
#endif
    QPointer<QWoLoadingWidget> m_loading;
    QPointer<QWoTermMask> m_mask;    
    EConnectionState m_connState;
    bool m_smartResize;
    bool m_autoReconnect;
};
