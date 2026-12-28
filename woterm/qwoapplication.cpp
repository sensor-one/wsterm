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

#include "qwoapplication.h"
#include "qwosetting.h"
#include "qkxprocesslaunch.h"
#include "qwomainwindow.h"
#include "qwotunneldialog.h"
#include "qkxmessagebox.h"
#include "qwotheme.h"

#include "qkxscriptremotecommand.h"
#include "qkxscriptfilecontentcommand.h"
#include "qkxscriptfiletransfercommand.h"
#include "qkxscriptlocalcommand.h"
#include "qkxscriptfilelistcommand.h"
#include "qkxscriptbigscriptcommand.h"
#include "qkxdirassist.h"
#include "qkxfileassist.h"
#include "qkxlocalpeer.h"
#include "qkxver.h"

#include <QStyleFactory>
#include <QDebug>
#include <QMenu>
#include <QFile>
#include <QIcon>
#include <QDir>
#include <QTranslator>
#include <QLibraryInfo>
#include <QLibrary>
#include <QTimer>
#include <QQmlEngine>
#include <QJSEngine>
#include <QQuickStyle>
#include <QProcess>
#include <QComboBox>
#include <QStyledItemDelegate>
#include <QFontDatabase>
#include <QLocale>
#include <QLayout>
#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#endif

QWoApplication::QWoApplication(int &argc, char **argv)
    : QApplication(argc, argv)
{
    QWoSetting::requireDataDirectory();
    QKxVer::installQSettingCipher();
    setWindowIcon(QWoSetting::appWindowIcon());
    QString path = applicationDirPath();
    addLibraryPath(path);
    QString libPath = QDir::cleanPath(path + "/../lib");
    if(QFile::exists(libPath)) {
        addLibraryPath(libPath);
    }

    QMetaObject::invokeMethod(this, "init", Qt::QueuedConnection);
}

QWoApplication *QWoApplication::instance()
{
    return qobject_cast<QWoApplication*>(QCoreApplication::instance());
}

void QWoApplication::applyDefaultUiFont(bool refreshWidgets)
{
    const int pt = QWoSetting::uiFontSize();
#ifdef Q_OS_WIN
    const QStringList families = QFontDatabase().families();
    const bool preferZh = QWoSetting::isChineseLanguageFile()
        || QLocale::system().language() == QLocale::Chinese;
    QString primary;
    if(preferZh) {
        if(families.contains(QStringLiteral("Microsoft YaHei UI"))) {
            primary = QStringLiteral("Microsoft YaHei UI");
        } else if(families.contains(QStringLiteral("Microsoft YaHei"))) {
            primary = QStringLiteral("Microsoft YaHei");
        } else if(families.contains(QStringLiteral("Segoe UI"))) {
            primary = QStringLiteral("Segoe UI");
        }
    } else {
        if(families.contains(QStringLiteral("Segoe UI"))) {
            primary = QStringLiteral("Segoe UI");
        } else if(families.contains(QStringLiteral("Microsoft YaHei UI"))) {
            primary = QStringLiteral("Microsoft YaHei UI");
        } else if(families.contains(QStringLiteral("Microsoft YaHei"))) {
            primary = QStringLiteral("Microsoft YaHei");
        }
    }
    if(!primary.isEmpty()) {
        if(primary == QLatin1String("Segoe UI")) {
            QStringList fallbacks;
            if(families.contains(QStringLiteral("Microsoft YaHei UI"))) {
                fallbacks << QStringLiteral("Microsoft YaHei UI");
            }
            if(families.contains(QStringLiteral("Microsoft YaHei"))) {
                fallbacks << QStringLiteral("Microsoft YaHei");
            }
            if(!fallbacks.isEmpty()) {
                QFont::insertSubstitutions(primary, fallbacks);
            }
        }
        QFont uiFont(primary, pt);
        uiFont.setStyleStrategy(QFont::PreferAntialias);
        QApplication::setFont(uiFont);
        QApplication::setFont(uiFont, "QMenuBar");
        QApplication::setFont(uiFont, "QMenu");
        QApplication::setFont(uiFont, "QStatusBar");
        QApplication::setFont(uiFont, "QToolBar");
        QApplication::setFont(uiFont, "QToolButton");
        QApplication::setFont(uiFont, "QPushButton");
        QApplication::setFont(uiFont, "QTabBar");
    }
#else
    QFont uiFont = QApplication::font();
    uiFont.setPointSize(pt);
    QApplication::setFont(uiFont);
#endif
    if(refreshWidgets && qApp != nullptr) {
        const QString curQss = qApp->styleSheet();
        if(!curQss.isEmpty()) {
            qApp->setStyleSheet(curQss);
        }
        const QWidgetList tops = QApplication::topLevelWidgets();
        for(QWidget *tw : tops) {
            if(tw == nullptr) {
                continue;
            }
            if(QStyle *st = tw->style()) {
                st->unpolish(tw);
                st->polish(tw);
            }
            const QList<QLayout*> layouts = tw->findChildren<QLayout*>();
            for(QLayout *lay : layouts) {
                if(lay != nullptr) {
                    lay->invalidate();
                }
            }
            tw->updateGeometry();
            tw->update();
        }
    }
}

void QWoApplication::applyWindowsDarkTitleBar(QWidget *w, bool force)
{
#ifdef Q_OS_WIN
    if(w == nullptr || !w->isWindow() || !w->testAttribute(Qt::WA_WState_Created)) {
        return;
    }
    const Qt::WindowFlags flags = w->windowFlags();
    const Qt::WindowType winType = static_cast<Qt::WindowType>(flags & Qt::WindowType_Mask);
    if(winType == Qt::Popup || winType == Qt::ToolTip || winType == Qt::SplashScreen
       || (flags & Qt::FramelessWindowHint)) {
        return;
    }
    const int wantDark = QWoTheme::instance()->isDarkSkin() ? 1 : 0;
    const QVariant prev = w->property("_woDwmDarkMode");
    if(!force && prev.isValid() && prev.toInt() == wantDark) {
        return;
    }
    HWND hwnd = reinterpret_cast<HWND>(w->winId());
    if(hwnd == nullptr) {
        return;
    }
    typedef HRESULT (WINAPI *DwmSetWindowAttributeFn)(HWND, DWORD, LPCVOID, DWORD);
    static DwmSetWindowAttributeFn s_setAttr = nullptr;
    static bool s_resolved = false;
    if(!s_resolved) {
        s_resolved = true;
        QLibrary dwm(QStringLiteral("dwmapi"));
        s_setAttr = reinterpret_cast<DwmSetWindowAttributeFn>(dwm.resolve("DwmSetWindowAttribute"));
    }
    if(s_setAttr != nullptr) {
        BOOL useDark = (wantDark != 0) ? TRUE : FALSE;
        const DWORD kDwmwaUseImmersiveDarkMode = 20;
        const DWORD kDwmwaUseImmersiveDarkModeBefore20H1 = 19;
        if(FAILED(s_setAttr(hwnd, kDwmwaUseImmersiveDarkMode, &useDark, sizeof(useDark)))) {
            s_setAttr(hwnd, kDwmwaUseImmersiveDarkModeBefore20H1, &useDark, sizeof(useDark));
        }
        ::SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                       SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }
    w->setProperty("_woDwmDarkMode", wantDark);
#else
    Q_UNUSED(w);
    Q_UNUSED(force);
#endif
}

void QWoApplication::refreshAllTopLevelTitleBars()
{
#ifdef Q_OS_WIN
    const QWidgetList tops = QApplication::topLevelWidgets();
    for(QWidget *tw : tops) {
        applyWindowsDarkTitleBar(tw, true);
    }
#endif
}

void QWoApplication::setWindowOpacity(QWidget *w)
{
    qreal opacity = QWoSetting::windownOpacity();
    opacity = 0.7;
    opacity = qBound<qreal>(0.3, opacity, 1.0);
    w->setAttribute(Qt::WA_TranslucentBackground, true);
    w->setWindowOpacity(opacity);
}

bool QWoApplication::notify(QObject *receiver, QEvent *ev)
{
    if(ev && ev->type() == QEvent::Polish) {
        if(QComboBox *combo = qobject_cast<QComboBox*>(receiver)) {
            if(!combo->property("_woStyledDelegate").toBool()) {
                combo->setProperty("_woStyledDelegate", true);
                if(qobject_cast<QStyledItemDelegate*>(combo->itemDelegate()) == nullptr) {
                    combo->setItemDelegate(new QStyledItemDelegate(combo));
                }
            }
        }
    }
#ifdef Q_OS_WIN
    if(ev && (ev->type() == QEvent::Show || ev->type() == QEvent::WinIdChange)) {
        if(QWidget *w = qobject_cast<QWidget*>(receiver)) {
            if(w->isWindow()) {
                applyWindowsDarkTitleBar(w);
            }
        }
    }
#endif
    const bool handled = QApplication::notify(receiver, ev);
#ifdef Q_OS_WIN
    if(ev && ev->type() == QEvent::Show) {
        if(QWidget *w = qobject_cast<QWidget*>(receiver)) {
            if(w->isWindow()) {
                applyWindowsDarkTitleBar(w);
            }
        }
    }
#endif
    return handled;
}

QWoMainApplication::QWoMainApplication(int &argc, char **argv)
    : QWoApplication(argc, argv)
{
    qmlRegisterType<QKxScriptRemoteCommand>("RemoteCommand", 1,0, "RemoteCommand");
    qmlRegisterType<QKxScriptLocalCommand>("LocalCommand", 1,0, "LocalCommand");
    qmlRegisterType<QKxScriptFileTransferCommand>("FileTransferCommand", 1,0, "FileTransferCommand");
    qmlRegisterType<QKxScriptFileListCommand>("FileListCommand", 1,0, "FileListCommand");
    qmlRegisterType<QKxScriptFileContentCommand>("FileContentCommand", 1,0, "FileContentCommand");
    qmlRegisterType<QKxScriptBigScriptCommand>("BigScriptCommand", 1,0, "BigScriptCommand");
    qmlRegisterType<QKxDirAssist>("LocalDir", 1,0, "LocalDir");
    qmlRegisterType<QKxFileAssist>("LocalFile", 1,0, "LocalFile");
}

QWidget *QWoMainApplication::mainWindow()
{
    return m_main;
}

void QWoMainApplication::init()
{
    m_main = new QWoMainWindow();
#ifdef Q_OS_WIN
    // Create the native HWND and bind WM_SETICON + Shell PropertyStore before ShowWindow
    // registers the window with Windows 10/11 Explorer taskbar.
    m_main->winId();
    m_main->applyWindowsAppIcon(false);
#endif
    m_main->show();
    QMetaObject::invokeMethod(m_main, "onAppStart", Qt::QueuedConnection);
}


QWoTunnelApplication::QWoTunnelApplication(int &argc, char **argv)
    : QWoApplication(argc, argv)
{
    setQuitOnLastWindowClosed(false);
    QObject::connect(this, SIGNAL(aboutToQuit()), this, SLOT(onAboutToQuit()));
    m_peer = new QKxLocalPeer("tunnel", this);
    QObject::connect(m_peer, SIGNAL(messageReceived(QString)), this, SLOT(onMessageReceived(QString)));
}

bool QWoTunnelApplication::isClient()
{
    return m_peer->isClient();
}

void QWoTunnelApplication::sendMessage(const QString &msg)
{
    m_peer->sendMessage(msg);
}

QWidget *QWoTunnelApplication::mainWindow()
{
    return m_main;
}

void QWoTunnelApplication::init()
{
    QMenu *menu = new QMenu();
    menu->addAction(QIcon(":/woterm/resource/images/tunnel.png"), QObject::tr("Show tunnel window"), this, SLOT(onShowWindow()));
    menu->addAction(QIcon(":/woterm/resource/images/woterm.png"), QObject::tr("New session"), this, SLOT(onNewSessionWindow()));
    menu->addAction(QIcon(":/woterm/resource/images/reload.png"), QObject::tr("Restart application"), this, SLOT(onRestartApplication()));
    menu->addAction(QIcon(":/woterm/resource/images/exit.png"), QObject::tr("Exit"), this, SLOT(onAboutToQuit()));
    m_menu = menu;

    m_tray.setIcon(QIcon(":/woterm/resource/images/tunnel.png"));
    m_tray.setToolTip(QObject::tr("FOSTerm tunnel daemon"));
    m_tray.setContextMenu(menu);
    m_tray.show();

    QObject::connect(menu, SIGNAL(aboutToShow()), this, SLOT(onMenuAboutToShow()));
    QObject::connect(&m_tray, SIGNAL(activated(QSystemTrayIcon::ActivationReason)), this, SLOT(onTrayActive(QSystemTrayIcon::ActivationReason)));

    m_main = new QWoTunnelDialog();
    m_main->show();
}

void QWoTunnelApplication::onTrayActive(QSystemTrayIcon::ActivationReason reason)
{
    if(reason == QSystemTrayIcon::DoubleClick/*|| reason == QSystemTrayIcon::Context || reason == QSystemTrayIcon::Trigger*/) {
        onShowWindow();
    }
}

void QWoTunnelApplication::onMenuAboutToShow()
{

}

void QWoTunnelApplication::onShowWindow()
{
    if(m_main->isVisible()) {
        return;
    }
    m_main->show();
}

void QWoTunnelApplication::onNewSessionWindow()
{
    QString pathApp = QCoreApplication::applicationFilePath();
    QString cmd = QString("\"%1\"").arg(pathApp);
    QProcess::startDetached(cmd);
}

void QWoTunnelApplication::onAboutToQuit()
{
    m_tray.setVisible(false);
    QCoreApplication::quit();
}

void QWoTunnelApplication::onRestartApplication()
{
    m_peer->close();
    QString pathApp = QCoreApplication::applicationFilePath();
    QString cmd = QString("\"%1\" --tunnel").arg(pathApp);
    QProcess::startDetached(cmd);
    onAboutToQuit();
}

void QWoTunnelApplication::onMessageReceived(const QString &msg)
{
    if(msg == "active") {
        onDelayActiveWindow();
        //QTimer::singleShot(1000, this, SLOT(onDelayActiveWindow()));
    }
}
#ifdef Q_OS_WIN
#include <Windows.h>
void QWoTunnelApplication::onDelayActiveWindow()
{
    onShowWindow();
    m_main->activateWindow();
    m_main->raise();
    WId wid = m_main->winId();
    ::SetForegroundWindow(HWND(wid));
}
#else
void QWoTunnelApplication::onDelayActiveWindow()
{
    onShowWindow();
    m_main->activateWindow();
    m_main->raise();
}
#endif
