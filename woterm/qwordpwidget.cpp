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

#include "qwordpwidget.h"
#include "qwosshconf.h"

#include "qwoloadingwidget.h"
#include "qwotermmask.h"

#include "qrdpwidget.h"
#include "qwoutils.h"
#include "qwoshower.h"
#include "qwosetting.h"
#include "qwomainwindow.h"

#include <QCloseEvent>
#include <QVBoxLayout>
#include <QDebug>
#include <QDesktopWidget>
#include <QUuid>
#include <QPainter>
#include <QApplication>
#include <QScreen>
#include <QShowEvent>
#include <QTimer>

#ifdef FOSTERM_WIN_NATIVE_RDP
#include <QAxWidget>
#include <QAxObject>

namespace {

QAxObject *queryWinRdpAdvancedSettings(QAxWidget *ax)
{
    if(ax == nullptr || ax->isNull()) {
        return nullptr;
    }
    static const char *kNames[] = {
        "AdvancedSettings9",
        "AdvancedSettings8",
        "AdvancedSettings7",
        "AdvancedSettings6",
        "AdvancedSettings2",
        "AdvancedSettings"
    };
    for(size_t i = 0; i < sizeof(kNames) / sizeof(kNames[0]); ++i) {
        QAxObject *adv = ax->querySubObject(kNames[i]);
        if(adv != nullptr && !adv->isNull()) {
            return adv;
        }
        delete adv;
    }
    return nullptr;
}

quint32 normalizeRdpScaleFactor(qreal dpr)
{
    const int pct = qRound(dpr * 100.0);
    static const quint32 kSupported[] = {100, 125, 150, 175, 200, 225, 250, 300, 350, 400, 450, 500};
    quint32 best = 100;
    int bestDiff = qAbs(pct - 100);
    for(size_t i = 1; i < sizeof(kSupported) / sizeof(kSupported[0]); ++i) {
        int diff = qAbs(pct - int(kSupported[i]));
        if(diff < bestDiff) {
            bestDiff = diff;
            best = kSupported[i];
        }
    }
    return best;
}

QString formatRdpDisconnectReason(int reason)
{
    switch(reason) {
    case 1:
    case 2:
    case 3:
        return QWoRdpWidget::tr("RDP session disconnected");
    case 260:
        return QWoRdpWidget::tr("RDP error: DNS lookup failed");
    case 264:
        return QWoRdpWidget::tr("RDP error: connection timed out");
    case 516:
        return QWoRdpWidget::tr("RDP error: unable to establish connection (check host/port 3389)");
    case 2055:
        return QWoRdpWidget::tr("RDP error: login failed (check username/password)");
    case 2825:
        return QWoRdpWidget::tr("RDP error: remote computer requires Network Level Authentication (NLA)");
    default:
        return QWoRdpWidget::tr("RDP disconnected (code %1)").arg(reason);
    }
}

} // namespace
#endif

QWoRdpWidget::QWoRdpWidget(const QString &target, QWidget *parent)
    : QWidget(parent)
    , m_target(target)
#ifdef FOSTERM_WIN_NATIVE_RDP
    , m_useWinNativeRdp(true)
    , m_fixedDesktopSize(false)
#endif
    , m_connState(ECS_Connecting)
    , m_smartResize(true)
    , m_autoReconnect(false)
{
    m_area = new QScrollArea(this);
    m_area->setFrameShape(QFrame::NoFrame);
    m_area->setContentsMargins(0, 0, 0, 0);
    m_area->setStyleSheet(QStringLiteral("background-color: #000000;"));

    m_loading = new QWoLoadingWidget(QColor(18,150,219), this);
    m_mask = new QWoTermMask(this);
    QObject::connect(m_mask, SIGNAL(aboutToClose(QCloseEvent*)), this, SLOT(onForceToCloseThisSession()));
    QObject::connect(m_mask, SIGNAL(reconnect()), this, SLOT(onSessionReconnect()));

#ifdef FOSTERM_WIN_NATIVE_RDP
    m_resizeTimer = new QTimer(this);
    m_resizeTimer->setSingleShot(true);
    QObject::connect(m_resizeTimer, SIGNAL(timeout()), this, SLOT(onApplyDynamicDisplayResize()));
#else
    m_rdp = QRdpWidget::create(false, m_area);
    m_area->setWidget(m_rdp);
    QObject::connect(m_rdp, SIGNAL(connectingArrived()), this, SLOT(onConnectingArrived()));
    QObject::connect(m_rdp, SIGNAL(connectedArrived()), this, SLOT(onConnectedArrived()));
    QObject::connect(m_rdp, SIGNAL(disconnectedArrived()), this, SLOT(onDisconnectedArrived()));
    m_rdp->hide();
#endif

    QMetaObject::invokeMethod(this, "reconnect", Qt::QueuedConnection);
}

QWoRdpWidget::~QWoRdpWidget()
{
#ifdef FOSTERM_WIN_NATIVE_RDP
    destroyWinRdpControl();
#endif
}

bool QWoRdpWidget::smartResize() const
{
    return m_smartResize;
}

void QWoRdpWidget::setSmartResize(bool on)
{
    m_smartResize = on;
#ifdef FOSTERM_WIN_NATIVE_RDP
    if(m_useWinNativeRdp && m_ax && !m_ax->isNull()) {
        QAxObject *adv = queryWinRdpAdvancedSettings(m_ax);
        if(adv) {
            adv->setProperty("SmartSizing", m_smartResize);
            delete adv;
        }
    }
#endif
    QMetaObject::invokeMethod(this, "resizeRdpWidget", Qt::QueuedConnection);
}

bool QWoRdpWidget::isConnected()
{
#ifdef FOSTERM_WIN_NATIVE_RDP
    if(m_useWinNativeRdp) {
        return m_connState == ECS_Connected;
    }
#endif
    return m_rdp && m_rdp->connectionStatus() == QRdpWidget::eConnected;
}

QWoRdpWidget::EConnectionState QWoRdpWidget::connectionState() const
{
    return m_connState;
}

void QWoRdpWidget::setConnectionState(EConnectionState state)
{
    if(m_connState != state) {
        m_connState = state;
        emit connectionStateChanged();
    }
}

void QWoRdpWidget::stop()
{
#ifdef FOSTERM_WIN_NATIVE_RDP
    if(m_useWinNativeRdp) {
        if(m_ax && !m_ax->isNull() && m_connState != ECS_Disconnected) {
            m_ax->dynamicCall("Disconnect()");
        }
        return;
    }
#endif
    if(m_rdp) {
        m_rdp->stop();
    }
}

void QWoRdpWidget::closeEvent(QCloseEvent *event)
{
    emit aboutToClose(event);
    if(event->isAccepted()) {
        return;
    }
#ifdef FOSTERM_WIN_NATIVE_RDP
    destroyWinRdpControl();
#endif
    QWidget::closeEvent(event);
}

void QWoRdpWidget::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    QSize sz = event->size();
    m_area->setGeometry(0, 0, sz.width(), sz.height());
    m_loading->setGeometry(0, 0, sz.width(), sz.height());
    m_mask->setGeometry(0, 0, sz.width(), sz.height());
    QMetaObject::invokeMethod(this, "resizeRdpWidget", Qt::QueuedConnection);
}

void QWoRdpWidget::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
#ifdef FOSTERM_WIN_NATIVE_RDP
    if(m_useWinNativeRdp && m_connState == ECS_Connected && m_smartResize && !m_fixedDesktopSize) {
        if(m_resizeTimer) {
            m_resizeTimer->start(200);
        }
    }
#endif
}

bool QWoRdpWidget::focusNextPrevChild(bool next)
{
    Q_UNUSED(next);
    return false;
}

void QWoRdpWidget::onSessionReconnect()
{
    QMetaObject::invokeMethod(this, "reconnect", Qt::QueuedConnection);
}

void QWoRdpWidget::onForceToCloseThisSession()
{
    QWoShower::forceToCloseTopLevelWidget(this);
}

void QWoRdpWidget::onFinished()
{
    setConnectionState(ECS_Disconnected);
    m_mask->setVisible(true);
    m_mask->raise();
    m_loading->setVisible(false);
#ifdef FOSTERM_WIN_NATIVE_RDP
    if(m_ax) {
        m_ax->hide();
    }
#endif
    if(m_rdp) {
        m_rdp->hide();
    }
}

void QWoRdpWidget::onConnectingArrived()
{
    setConnectionState(ECS_Connecting);
    m_mask->hide();
#ifdef FOSTERM_WIN_NATIVE_RDP
    if(!m_useWinNativeRdp)
#endif
    {
        m_loading->show();
        m_loading->raise();
    }
}

void QWoRdpWidget::onConnectedArrived()
{
    setConnectionState(ECS_Connected);
    m_loading->hide();
    m_mask->hide();
#ifdef FOSTERM_WIN_NATIVE_RDP
    if(m_useWinNativeRdp && m_ax) {
        m_ax->show();
        m_ax->setFocus();
    }else
#endif
    if(m_rdp) {
        m_rdp->show();
    }

    QMetaObject::invokeMethod(this, "resizeRdpWidget", Qt::QueuedConnection);
}

void QWoRdpWidget::onDisconnectedArrived()
{
    setConnectionState(ECS_Disconnected);
    m_loading->hide();
#ifdef FOSTERM_WIN_NATIVE_RDP
    if(m_resizeTimer) {
        m_resizeTimer->stop();
    }
    if(m_ax) {
        m_ax->hide();
    }
#endif
    if(m_rdp) {
        m_rdp->hide();
    }
    m_mask->show();
    m_mask->raise();
}

#ifdef FOSTERM_WIN_NATIVE_RDP
bool QWoRdpWidget::createWinRdpControl()
{
    destroyWinRdpControl();

    QAxWidget *ax = new QAxWidget(m_area);
    ax->setFocusPolicy(Qt::StrongFocus);

    // Try newest MsRdpClient COM control first for Win10/11 dynamic display & DPI support.
    static const char *kClsids[] = {
        "{A3BC03A0-041D-42E3-AD22-882B7865C9C5}", // MsRdpClient10NotSafeForScripting (Win10 1809+ / Win11)
        "{8B918B82-7985-4C24-89DF-C33AD2BBFBCD}", // MsRdpClient9NotSafeForScripting  (Win8.1 / Win10)
        "{5F681803-2900-4C43-A1CC-CF405404A676}", // MsRdpClient8NotSafeForScripting  (Win8)
        "{A9D7038D-B5ED-472E-9C47-94BEA90A5910}", // MsRdpClient7NotSafeForScripting  (Win7)
        "MsTscAx.MsTscAx"                         // Generic ProgID fallback
    };

    bool ok = false;
    for(size_t i = 0; i < sizeof(kClsids) / sizeof(kClsids[0]); ++i) {
        if(ax->setControl(QString::fromLatin1(kClsids[i])) && !ax->isNull()) {
            ok = true;
            break;
        }
    }

    if(!ok) {
        delete ax;
        qWarning() << "QWoRdpWidget: failed to instantiate Windows MsRdpClient ActiveX control";
        return false;
    }

    m_ax = ax;
    m_area->setWidget(m_ax);
    QObject::connect(m_ax, SIGNAL(OnConnecting()), this, SLOT(onConnectingArrived()));
    QObject::connect(m_ax, SIGNAL(OnConnected()), this, SLOT(onConnectedArrived()));
    QObject::connect(m_ax, SIGNAL(OnLoginComplete()), this, SLOT(onConnectedArrived()));
    QObject::connect(m_ax, SIGNAL(OnDisconnected(int)), this, SLOT(onWinRdpDisconnected(int)));
    return true;
}

void QWoRdpWidget::destroyWinRdpControl()
{
    if(m_resizeTimer) {
        m_resizeTimer->stop();
    }
    if(m_ax == nullptr) {
        return;
    }
    QAxWidget *ax = m_ax;
    m_ax = nullptr;
    ax->disconnect(this);
    if(m_connState != ECS_Disconnected && !ax->isNull()) {
        ax->dynamicCall("Disconnect()");
    }
    ax->hide();
    ax->clear();
    if(m_area && m_area->widget() == ax) {
        m_area->takeWidget();
    }
    ax->setParent(nullptr);
    delete ax;
}

void QWoRdpWidget::onWinRdpDisconnected(int discReason)
{
    if(QWoMainWindow *mw = QWoMainWindow::instance()) {
        mw->showTemporaryStatus(formatRdpDisconnectReason(discReason), 5000);
    }
    onDisconnectedArrived();
}

void QWoRdpWidget::onApplyDynamicDisplayResize()
{
    if(!m_useWinNativeRdp || m_ax == nullptr || m_ax->isNull()) {
        return;
    }
    if(m_connState != ECS_Connected || !m_smartResize || m_fixedDesktopSize || !isVisible()) {
        return;
    }
    QSize vp = m_area ? m_area->viewport()->size() : size();
    if(vp.width() < 200 || vp.height() < 200) {
        return;
    }
    const qreal dpr = devicePixelRatioF() > 0.0 ? devicePixelRatioF() : 1.0;
    quint32 physW = static_cast<quint32>(qBound(200, qRound(vp.width() * dpr), 8192));
    quint32 physH = static_cast<quint32>(qBound(200, qRound(vp.height() * dpr), 8192));
    physW &= ~1u;
    physH &= ~1u;
    if(QSize(int(physW), int(physH)) == m_lastAppliedDisplaySize) {
        return;
    }
    const quint32 mmW = qBound(200u, (physW * 254u) / 960u, 10000u);
    const quint32 mmH = qBound(200u, (physH * 254u) / 960u, 10000u);
    const quint32 scaleFactor = normalizeRdpScaleFactor(dpr);

    m_lastAppliedDisplaySize = QSize(int(physW), int(physH));
    m_desktopSize = m_lastAppliedDisplaySize;
    m_ax->dynamicCall("UpdateSessionDisplaySettings(uint,uint,uint,uint,uint,uint,uint)",
                      physW, physH, mmW, mmH, quint32(0), scaleFactor, quint32(100));
}
#endif

void QWoRdpWidget::reconnect()
{
    const HostInfo& hi = QWoSshConf::instance()->find(m_target);
    if(hi.host.trimmed().isEmpty()) {
        onDisconnectedArrived();
        return;
    }

    QDesktopWidget desk;
    int idx = desk.screenNumber(this);
    QList<QScreen*> screens = QApplication::screens();
    if(idx < 0 || idx >= screens.length()) {
        idx = 0;
    }
    QScreen *screen = screens.isEmpty() ? nullptr : screens.at(idx);
    const qreal dpr = screen ? screen->devicePixelRatio() : 1.0;
    const QRect rt = screen ? screen->geometry() : QRect(0, 0, 1280, 800);
    int width = qRound(rt.width() * dpr);
    int height = qRound(rt.height() * dpr);

    QVariantMap mdata = hi.merge(hi.type, QWoSetting::rdpDefault());

    bool fixedDesktop = false;
    if(mdata.contains("desktopType")) {
        QString deskType = mdata.value("desktopType", "desktop").toString();
        if(deskType == "fix") {
            int w = mdata.value("desktopWidth", rt.width()).toInt();
            int h = mdata.value("desktopHeight", rt.height()).toInt();
            if(w > 10 && h > 10) {
                width = w;
                height = h;
                fixedDesktop = true;
            }
        }
    }

#ifdef FOSTERM_WIN_NATIVE_RDP
    if(m_useWinNativeRdp) {
        // When not using fixed desktop size, match the current FOSTerm tab viewport size.
        if(!fixedDesktop && m_area && m_area->viewport()->width() >= 320 && m_area->viewport()->height() >= 240) {
            width = qRound(m_area->viewport()->width() * dpr);
            height = qRound(m_area->viewport()->height() * dpr);
        }
        width = qBound(320, (width + 3) & (~3), 8192);
        height = qBound(240, height & (~1), 8192);

        m_smartResize = !mdata.value("noSmartResize", false).toBool();
        m_autoReconnect = mdata.value("autoReconnect", false).toBool();
        m_fixedDesktopSize = fixedDesktop;
        m_desktopSize = QSize(width, height);
        m_lastAppliedDisplaySize = m_desktopSize;

        // Recreate a fresh MsRdpClient instance on reconnect so all properties are writable.
        if(!createWinRdpControl()) {
            m_useWinNativeRdp = false;
        }
    }

    if(m_useWinNativeRdp && m_ax && !m_ax->isNull()) {
        int colorDepth = mdata.value("colorDepth", 32).toInt();
        if(colorDepth != 16 && colorDepth != 24 && colorDepth != 32) {
            colorDepth = 32;
        }
        int audioMode = mdata.value("audioMode", 0).toInt();
        if(audioMode < 0 || audioMode > 2) {
            audioMode = 0;
        }

        // Standard Microsoft IMsRdpClientAdvancedSettings::PerformanceFlags bits
        int perfFlags = 0;
        if(mdata.value("noContent", false).toBool()) {
            perfFlags |= 0x02; // TS_PERF_DISABLE_FULLWINDOWDRAG
        }
        if(mdata.value("noWallpaper", false).toBool()) {
            perfFlags |= 0x01; // TS_PERF_DISABLE_WALLPAPER
        }
        if(mdata.value("noTheme", false).toBool()) {
            perfFlags |= 0x08; // TS_PERF_DISABLE_THEMING
        }
        if(!mdata.value("noFontSmooth", false).toBool()) {
            perfFlags |= 0x80; // TS_PERF_ENABLE_FONT_SMOOTHING
        }

        QString domain;
        QString userName = hi.user.trimmed();
        int slashIdx = userName.indexOf(QLatin1Char('\\'));
        if(slashIdx > 0) {
            domain = userName.left(slashIdx);
            userName = userName.mid(slashIdx + 1);
        }

        m_ax->setProperty("Server", hi.host.trimmed());
        if(!domain.isEmpty()) {
            m_ax->setProperty("Domain", domain);
        }
        if(!userName.isEmpty()) {
            m_ax->setProperty("UserName", userName);
        }
        m_ax->setProperty("DesktopWidth", width);
        m_ax->setProperty("DesktopHeight", height);
        m_ax->setProperty("ColorDepth", colorDepth);
        m_ax->setProperty("FullScreen", false);

        QAxObject *adv = queryWinRdpAdvancedSettings(m_ax);
        if(adv != nullptr) {
            adv->setProperty("RDPPort", hi.port > 0 ? hi.port : 3389);
            if(!hi.password.isEmpty()) {
                adv->setProperty("ClearTextPassword", hi.password);
            }
            adv->setProperty("EnableCredSspSupport", true);
            adv->setProperty("NegotiateSecurityLayer", true);
            adv->setProperty("AuthenticationLevel", 2);
            adv->setProperty("SmartSizing", m_smartResize);
            adv->setProperty("RedirectClipboard", true);
            adv->setProperty("RedirectDrives", false);
            adv->setProperty("RedirectPrinters", false);
            adv->setProperty("AudioRedirectionMode", audioMode);
            adv->setProperty("PerformanceFlags", perfFlags);
            adv->setProperty("EnableAutoReconnect", m_autoReconnect);
            adv->setProperty("ContainerHandledFullScreen", false);
            adv->setProperty("DisplayConnectionBar", false);
            adv->setProperty("GrabFocusOnConnect", true);
            delete adv;
        }

        QAxObject *sec = m_ax->querySubObject("SecuredSettings2");
        if(sec != nullptr && !sec->isNull()) {
            sec->setProperty("KeyboardHookMode", 2); // Remote in fullscreen only; keep Alt+Tab local in tab
        }
        delete sec;

        m_mask->setAutoReconnect(m_autoReconnect);
        m_mask->hide();
        m_loading->hide();
        setConnectionState(ECS_Connecting);

        // Ensure native HWND exists with valid geometry before calling Connect().
        QSize initialSz = m_smartResize && m_area && m_area->viewport()->width() > 0 && m_area->viewport()->height() > 0
            ? m_area->viewport()->size()
            : QSize(qMax(320, qRound(width / dpr)), qMax(240, qRound(height / dpr)));
        m_ax->resize(initialSz);
        m_ax->show();
        m_ax->winId();
        m_ax->dynamicCall("Connect()");
        return;
    }
#endif

    // Non-Windows or fallback path using QRdpWidget (FreeRDP / stub)
    if(m_rdp == nullptr) {
        m_rdp = QRdpWidget::create(false, m_area);
        m_area->setWidget(m_rdp);
        QObject::connect(m_rdp, SIGNAL(connectingArrived()), this, SLOT(onConnectingArrived()));
        QObject::connect(m_rdp, SIGNAL(connectedArrived()), this, SLOT(onConnectedArrived()));
        QObject::connect(m_rdp, SIGNAL(disconnectedArrived()), this, SLOT(onDisconnectedArrived()));
    }

    /* FIXME: desktopWidth has a limitation that it should be divisible by 4,
             *        otherwise the screen will crash when connecting to an XP desktop.*/
    width = (width + 3) & (~3);

    int colorDepth = mdata.value("colorDepth", 32).toInt();
    m_rdp->setColorDepth(colorDepth);

    int mode = mdata.value("audioMode", 0).toInt();
    if(mode == 0) {
        m_rdp->setAudioPlayMode(QRdpWidget::ePlayOnLocal);
    }else if(mode == 1) {
        m_rdp->setAudioPlayMode(QRdpWidget::ePlayOnServer);
    }else {
        m_rdp->setAudioPlayMode(QRdpWidget::ePlayDisable);
    }

    QRdpWidget::PerformanceFlags flags;
    bool noContent = mdata.value("noContent", false).toBool();
    if(noContent) {
        flags |= QRdpWidget::eDISABLE_FULLWINDOWDRAG;
    }
    bool noWallpaper = mdata.value("noWallpaper", false).toBool();
    if(noWallpaper) {
        flags |= QRdpWidget::eDISABLE_WALLPAPER;
    }

    bool noTheme = mdata.value("noTheme", false).toBool();
    if(noTheme) {
        flags |= QRdpWidget::eDISABLE_THEMING;
    }

    bool noSmooth = mdata.value("noFontSmooth", false).toBool();
    if(!noSmooth) {
        flags |= QRdpWidget::eENABLE_FONT_SMOOTHING;
    }

    m_smartResize = !mdata.value("noSmartResize", false).toBool();
    m_autoReconnect = mdata.value("autoReconnect", false).toBool();

    m_rdp->setPerformanceFlags(flags);
    m_rdp->setDesktopSize(width, height);
    m_rdp->start(hi.host, hi.port, hi.user, hi.password);
    m_rdp->resize(QSize(1024, 768));

    m_mask->setAutoReconnect(m_autoReconnect);
    m_mask->hide();
}

void QWoRdpWidget::resizeRdpWidget()
{
#ifdef FOSTERM_WIN_NATIVE_RDP
    if(m_useWinNativeRdp) {
        if(m_ax == nullptr) {
            return;
        }
        if(m_smartResize) {
            QSize sz = m_area ? m_area->viewport()->size() : size();
            if(sz.width() > 0 && sz.height() > 0) {
                m_ax->resize(sz);
            }
            if(m_connState == ECS_Connected && !m_fixedDesktopSize && m_resizeTimer) {
                m_resizeTimer->start(350);
            }
        }else if(m_desktopSize.isValid()) {
            const qreal dpr = devicePixelRatioF() > 0.0 ? devicePixelRatioF() : 1.0;
            m_ax->resize(qMax(320, qRound(m_desktopSize.width() / dpr)),
                         qMax(240, qRound(m_desktopSize.height() / dpr)));
        }
        return;
    }
#endif
    if(m_rdp == nullptr) {
        return;
    }
    if(m_smartResize) {
        QSize sz = m_area->size();
        m_rdp->resize(sz);
    }else{
        QSize ds = m_rdp->desktopSize();
        m_rdp->resize(ds);
    }
}
