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
#include "qwomainwindow.h"
#include "qwosetting.h"
#include "qwoshower.h"
#include "qwowidget.h"
#include "qkxtermitem.h"
#include "qwotermwidget.h"
#include "qwosessionlist.h"
#include "qwosftpsidepanel.h"
#include "qwocommanddispatch.h"
#include "qwosidedockcontainer.h"
#include "ui_qwomainwindow.h"
#include "qwosessionmanage.h"
#include "qwoaboutdialog.h"
#include "qwoversionupgradetipdialog.h"
#include "qwoadmindialog.h"
#include "qwoidentifydialog.h"
#include "version.h"
#include "qkxhttpclient.h"
#include "qwoutils.h"
#include "qwosettingdialog.h"
#include "qwosshconf.h"
#include "qwohostlistmodel.h"
#include "qwohosttreemodel.h"
#include "qwosessionproperty.h"
#include "qwosessionttyproperty.h"
#include "qwosessionrdpproperty.h"
#include "qwosessionvncproperty.h"
#include "qwosessionftpproperty.h"
#include "qwosystemoptiondialog.h"
#include "qwoopacitysettingdialog.h"
#include "qwosshconf.h"
#include "qwodbpowerbackupdialog.h"
#include "qwodbrestoredialog.h"
#include "qwodbbackupdialog.h"
#include "qwodbmigratedialog.h"
#include "qwodbpowerrestoredialog.h"
#include "qkxprocesslaunch.h"
#include "qkxmessagebox.h"
#include "qwomenubutton.h"
#include "qworecenthistory.h"
#include "qkxbuttonassist.h"
#include "qkxfilterlineedit.h"
#include "qwoplaybookmanagedialog.h"
#include "qwotunneldialog.h"
#include "qwotheme.h"
#include "qkxdockwidget.h"
#include "qkxver.h"
#include "version.h"
#include "qwotunnelserver.h"
#include "qwoquickconnectdialog.h"
#include "qwoquickconnectwidget.h"
#include "qwoquickcommandbar.h"
#include "qwocommandinputwidget.h"
#include "qwocommandhistory.h"

#include "qwotermwidgetimpl.h"
#include "qwosshtermwidgetimpl.h"
#include "qwosshtermwidget.h"
#include "qwopasswordinput.h"

#include <QApplication>
#include <QLineEdit>
#include <QFontDialog>
#include <QTextCodec>
#include <QFileDialog>
#include <QCloseEvent>
#include <QMenuBar>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QSplitter>
#include <QTabBar>
#include <QToolBar>
#include <QPushButton>
#include <QDesktopServices>
#include <QDir>
#include <QDockWidget>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTimer>
#include <QDebug>
#include <QProcess>
#include <QInputDialog>
#include <QToolButton>
#include <QLabel>
#include <QStatusBar>
#include <QShortcut>
#include <QSslSocket>
#include <QSpacerItem>
#include <QWindow>
#include <QScreen>
#include <QStyle>
#include <QLayout>
#include <QActionGroup>
#include <QScrollArea>
#include <QSet>
#include <QSignalBlocker>
#include <QDateTime>
#include <QMouseEvent>
#include <QCursor>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPixmap>
#include <QImage>
#include <QPaintEvent>
#include <QShowEvent>
#include <QStylePainter>
#include <QStyleOptionTab>
#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#include <ObjBase.h>
#include <Propsys.h>
#include <ShObjIdl.h>
#include <QLibrary>
#include <cstring>
#include <string>
#endif

namespace {

QIcon makeTabStatusDotIcon(const QColor &fillColor, const QColor &ringColor)
{
    QIcon icon;
    const int scales[2] = {1, 2};
    for(int s = 0; s < 2; ++s) {
        const int scale = scales[s];
        const int sz = 16 * scale;
        QPixmap pm(sz, sz);
        pm.fill(Qt::transparent);
        pm.setDevicePixelRatio(scale);

        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(QPen(ringColor, 1.0));
        p.setBrush(fillColor);
        p.drawEllipse(QPointF(8.0, 8.0), 4.25, 4.25);
        p.end();

        icon.addPixmap(pm);
    }
    return icon;
}

struct TabActivityPalette {
    QColor fill;
    QColor hoverFill;
    QColor border;
    QColor topBar;
    QColor text;
};

TabActivityPalette resolveTabActivityPalette(const QString &styleKey, bool isLightSkin)
{
    if(styleKey == QLatin1String("green")) {
        if(isLightSkin) {
            return {QColor("#E6F4EA"), QColor("#D5ECDC"), QColor("#5BA371"), QColor("#1A7F37"), QColor("#137333")};
        }
        return {QColor("#1E2E26"), QColor("#25392F"), QColor("#325E44"), QColor("#3FB950"), QColor("#7EE787")};
    }
    if(styleKey == QLatin1String("amber")) {
        if(isLightSkin) {
            return {QColor("#FBF3DC"), QColor("#F6E8C2"), QColor("#C99B32"), QColor("#B07D16"), QColor("#7D5700")};
        }
        return {QColor("#2F2A1F"), QColor("#3A3426"), QColor("#6E5A28"), QColor("#D29922"), QColor("#E3B341")};
    }
    if(styleKey == QLatin1String("teal")) {
        if(isLightSkin) {
            return {QColor("#E4F3F5"), QColor("#D2EAEE"), QColor("#4F9DAA"), QColor("#0E7490"), QColor("#115E6B")};
        }
        return {QColor("#1C2E32"), QColor("#23393E"), QColor("#33626B"), QColor("#39A7B2"), QColor("#76D1DA")};
    }
    if(styleKey == QLatin1String("lavender")) {
        if(isLightSkin) {
            return {QColor("#F1ECFC"), QColor("#E5DCF9"), QColor("#9F7AEA"), QColor("#7C3AED"), QColor("#5B21B6")};
        }
        return {QColor("#292436"), QColor("#332D44"), QColor("#57487D"), QColor("#9E7CF2"), QColor("#C5B2F8")};
    }
    if(styleKey == QLatin1String("graphite")) {
        if(isLightSkin) {
            return {QColor("#FFFFFF"), QColor("#F3F4F6"), QColor("#8C959F"), QColor("#1A7F37"), QColor("#1F2328")};
        }
        return {QColor("#32363E"), QColor("#3B404A"), QColor("#4C535F"), QColor("#3FB950"), QColor("#E6EDF3")};
    }
    // Default: "blue" (Ocean Blue)
    if(isLightSkin) {
        return {QColor("#E8F1FB"), QColor("#D8E7F8"), QColor("#669DF6"), QColor("#1A73E8"), QColor("#1557B0")};
    }
    return {QColor("#1D2A3A"), QColor("#243448"), QColor("#35567D"), QColor("#4B9CFF"), QColor("#8CC2FF")};
}

// QStyleSheetStyle ignores QTabBar::setTabTextColor() when QTabBar::tab defines
// a stylesheet color. This lightweight subclass preserves full QSS tab shapes
// while honoring per-tab custom text colors (e.g. red on disconnect).
class QWoMainTabBar : public QTabBar
{
public:
    explicit QWoMainTabBar(QWidget *parent = nullptr)
        : QTabBar(parent)
        , m_lastDpiX(-1)
        , m_lastDpiY(-1)
        , m_lastDpr(0.0)
        , m_dpiRefreshPending(false)
        , m_hoverTabIndex(-1)
    {
        QObject::connect(this, &QTabBar::currentChanged, this, [this](int) {
            updateCloseButtons();
        });
    }

    void scheduleLayoutRefresh()
    {
        if(m_dpiRefreshPending || !displayMetricsChanged()) {
            return;
        }
        m_dpiRefreshPending = true;
        QTimer::singleShot(0, this, [this]() {
            m_dpiRefreshPending = false;
            refreshLayoutForDpi();
        });
    }

private:
    bool displayMetricsChanged() const
    {
        return logicalDpiX() != m_lastDpiX || logicalDpiY() != m_lastDpiY
            || !qFuzzyCompare(devicePixelRatioF(), m_lastDpr);
    }

    void refreshLayoutForDpi()
    {
        m_lastDpiX = logicalDpiX();
        m_lastDpiY = logicalDpiY();
        m_lastDpr = devicePixelRatioF();
        if(QStyle *st = style()) {
            st->unpolish(this);
            st->polish(this);
        }
        QEvent styleEv(QEvent::StyleChange);
        QTabBar::changeEvent(&styleEv);
        QEvent fontEv(QEvent::FontChange);
        QTabBar::changeEvent(&fontEv);
        updateGeometry();
        if(QWidget *p = parentWidget()) {
            if(QLayout *lay = p->layout()) {
                lay->invalidate();
                lay->activate();
            }
            p->updateGeometry();
        }
        update();
    }

protected:
    bool eventFilter(QObject *obj, QEvent *ev) override
    {
        if(ev != nullptr) {
            const QEvent::Type t = ev->type();
            if(t == QEvent::Paint || t == QEvent::Enter) {
                const int n = count();
                for(int i = 0; i < n; ++i) {
                    if(tabButton(i, QTabBar::RightSide) == obj || tabButton(i, QTabBar::LeftSide) == obj) {
                        if(t == QEvent::Enter) {
                            if(m_hoverTabIndex != i) {
                                m_hoverTabIndex = i;
                                updateCloseButtons();
                            }
                        } else if(i != currentIndex() && i != m_hoverTabIndex) {
                            return true;
                        }
                        break;
                    }
                }
            }
        }
        return QTabBar::eventFilter(obj, ev);
    }

    void tabInserted(int index) override
    {
        QTabBar::tabInserted(index);
        installCloseButtonFilters();
        updateCloseButtons();
    }

    void tabRemoved(int index) override
    {
        QTabBar::tabRemoved(index);
        if(m_hoverTabIndex >= count()) {
            m_hoverTabIndex = -1;
        }
        updateCloseButtons();
    }

    void mouseMoveEvent(QMouseEvent *ev) override
    {
        const int idx = ev ? tabAt(ev->pos()) : -1;
        if(idx != m_hoverTabIndex) {
            m_hoverTabIndex = idx;
            updateCloseButtons();
        }
        QTabBar::mouseMoveEvent(ev);
    }

    void leaveEvent(QEvent *ev) override
    {
        if(m_hoverTabIndex != -1) {
            m_hoverTabIndex = -1;
            updateCloseButtons();
        }
        QTabBar::leaveEvent(ev);
    }

    bool event(QEvent *ev) override
    {
        if(ev != nullptr && ev->type() == QEvent::ScreenChangeInternal) {
            const bool handled = QTabBar::event(ev);
            scheduleLayoutRefresh();
            return handled;
        }
        return QTabBar::event(ev);
    }

    void paintEvent(QPaintEvent *ev) override
    {
        scheduleLayoutRefresh();
        bool hasCustomColor = false;
        const int n = count();
        for(int i = 0; i < n; ++i) {
            if(tabTextColor(i).isValid()) {
                hasCustomColor = true;
                break;
            }
        }
        if(!hasCustomColor) {
            QTabBar::paintEvent(ev);
            return;
        }

        const QObjectList &kids = children();
        for(int k = 0; k < kids.size(); ++k) {
            QWidget *cw = qobject_cast<QWidget*>(kids.at(k));
            if(cw != nullptr && cw->isVisible()
               && qstrcmp(cw->metaObject()->className(), "QMovableTabWidget") == 0) {
                QTabBar::paintEvent(ev);
                return;
            }
        }

        QStylePainter p(this);
        QRect clipRect = rect();
        for(int k = 0; k < kids.size(); ++k) {
            QToolButton *tb = qobject_cast<QToolButton*>(kids.at(k));
            if(tb != nullptr && tb->isVisible()) {
                bool isTabBtn = false;
                for(int i = 0; i < n; ++i) {
                    if(tabButton(i, QTabBar::LeftSide) == tb || tabButton(i, QTabBar::RightSide) == tb) {
                        isTabBtn = true;
                        break;
                    }
                }
                if(!isTabBtn) {
                    const QRect g = tb->geometry();
                    if(g.left() > clipRect.center().x()) {
                        clipRect.setRight(qMin(clipRect.right(), g.left() - 1));
                    }else if(g.right() < clipRect.center().x()) {
                        clipRect.setLeft(qMax(clipRect.left(), g.right() + 1));
                    }
                }
            }
        }
        if(clipRect.isValid()) {
            p.setClipRect(clipRect);
        }

        auto drawOneTab = [&](int idx) {
            QStyleOptionTab opt;
            initStyleOption(&opt, idx);
            if(ev != nullptr && !ev->rect().intersects(opt.rect)) {
                return;
            }
            const QColor customClr = tabTextColor(idx);
            if(!customClr.isValid()) {
                p.drawControl(QStyle::CE_TabBarTab, opt);
                return;
            }

            p.drawControl(QStyle::CE_TabBarTabShape, opt);

            const QWoShowerWidget *sw = tabData(idx).value<QWoShowerWidget*>();
            const bool isOutputActive = (sw != nullptr
                                         && sw->property("tabOutputActivityVisual").toBool()
                                         && !(opt.state & QStyle::State_Selected));
            if(isOutputActive) {
                const bool isLightSkin = (QWoTheme::instance()->skinUniqueName() == QLatin1String("light"));
                const bool isHovered = (opt.state & QStyle::State_MouseOver);
                const QString styleKey = property("tabOutputActivityStyle").toString();
                const TabActivityPalette pal = resolveTabActivityPalette(styleKey, isLightSkin);
                QRect cardRect = opt.rect.adjusted(0, 3, -5, 0);
                if(cardRect.width() < 12 || cardRect.height() < 12) {
                    cardRect = opt.rect;
                }
                const qreal r = 4.5;
                QPainterPath cardPath;
                cardPath.moveTo(cardRect.left(), cardRect.bottom() + 1);
                cardPath.lineTo(cardRect.left(), cardRect.top() + r);
                cardPath.quadTo(cardRect.left(), cardRect.top(), cardRect.left() + r, cardRect.top());
                cardPath.lineTo(cardRect.right() - r + 1, cardRect.top());
                cardPath.quadTo(cardRect.right() + 1, cardRect.top(), cardRect.right() + 1, cardRect.top() + r);
                cardPath.lineTo(cardRect.right() + 1, cardRect.bottom() + 1);
                cardPath.closeSubpath();

                p.save();
                p.setRenderHint(QPainter::Antialiasing, true);
                p.fillPath(cardPath, isHovered ? pal.hoverFill : pal.fill);
                p.setClipPath(cardPath, Qt::IntersectClip);
                // Bottom 2px accent bar distinguishes background output tabs from the active tab's top 3px warm-amber bar
                p.fillRect(QRect(cardRect.left(), cardRect.bottom() - 1, cardRect.width() + 1, 2), pal.topBar);
                p.setPen(QPen(pal.border, 1.0));
                p.drawLine(cardRect.left(), cardRect.top(), cardRect.right(), cardRect.top());
                p.drawLine(cardRect.left(), cardRect.top(), cardRect.left(), cardRect.bottom());
                p.drawLine(cardRect.right(), cardRect.top(), cardRect.right(), cardRect.bottom());
                p.restore();
            }

            const QRect textRect = style()->subElementRect(QStyle::SE_TabBarTabText, &opt, this);
            if(!opt.icon.isNull()) {
                QSize icSz = opt.iconSize;
                if(!icSz.isValid()) {
                    const int extent = style()->pixelMetric(QStyle::PM_TabBarIconSize, &opt, this);
                    icSz = QSize(extent, extent);
                }
                QIcon::Mode mode = (opt.state & QStyle::State_Enabled) ? QIcon::Normal : QIcon::Disabled;
                if(mode == QIcon::Normal && (opt.state & QStyle::State_HasFocus)) {
                    mode = QIcon::Active;
                }
                QIcon::State state = (opt.state & QStyle::State_Selected) ? QIcon::On : QIcon::Off;
                QRect iconRect(textRect.left() - icSz.width() - 4,
                               textRect.y() + (textRect.height() - icSz.height()) / 2,
                               icSz.width(),
                               icSz.height());
                if(layoutDirection() == Qt::RightToLeft) {
                    iconRect.moveLeft(textRect.right() + 4);
                    if(iconRect.right() > opt.rect.right() - 4) {
                        iconRect.moveRight(opt.rect.right() - 4);
                    }
                }else if(iconRect.left() < opt.rect.left() + 4) {
                    iconRect.moveLeft(opt.rect.left() + 4);
                }
                opt.icon.paint(&p, iconRect, Qt::AlignCenter, mode, state);
            }

            p.save();
            p.setClipRect(textRect, Qt::IntersectClip);
            if(isOutputActive) {
                QFont boldFt = p.font();
                boldFt.setBold(true);
                p.setFont(boldFt);
            }
            p.setPen(customClr);
            const QString drawTxt = (elideMode() != Qt::ElideNone && textRect.width() > 0)
                ? p.fontMetrics().elidedText(opt.text, elideMode(), textRect.width(), Qt::TextHideMnemonic)
                : opt.text;
            const int alignFlags = (drawTxt != opt.text)
                ? (Qt::AlignLeft | Qt::AlignVCenter | Qt::TextHideMnemonic)
                : (Qt::AlignCenter | Qt::TextHideMnemonic);
            p.drawText(textRect, alignFlags, drawTxt);
            p.restore();
        };

        const int sel = currentIndex();
        for(int i = 0; i < n; ++i) {
            if(i != sel) {
                drawOneTab(i);
            }
        }
        if(sel >= 0 && sel < n) {
            drawOneTab(sel);
        }
    }

private:
    void installCloseButtonFilters()
    {
        const int n = count();
        for(int i = 0; i < n; ++i) {
            QWidget *rb = tabButton(i, QTabBar::RightSide);
            if(rb != nullptr && !rb->property("_woHoverCloseFilter").toBool()) {
                rb->setProperty("_woHoverCloseFilter", true);
                rb->installEventFilter(this);
            }
            QWidget *lb = tabButton(i, QTabBar::LeftSide);
            if(lb != nullptr && !lb->property("_woHoverCloseFilter").toBool()) {
                lb->setProperty("_woHoverCloseFilter", true);
                lb->installEventFilter(this);
            }
        }
    }

    void updateCloseButtons()
    {
        installCloseButtonFilters();
        const int n = count();
        for(int i = 0; i < n; ++i) {
            if(QWidget *rb = tabButton(i, QTabBar::RightSide)) {
                rb->update();
            }
            if(QWidget *lb = tabButton(i, QTabBar::LeftSide)) {
                lb->update();
            }
        }
    }

    int m_lastDpiX;
    int m_lastDpiY;
    qreal m_lastDpr;
    bool m_dpiRefreshPending;
    int m_hoverTabIndex;
};

struct StatusQuickButtonDef {
    const char *key;
    const char *label;
    const char *icon;
    bool isPanelToggle;
    bool defaultVisible;
};

static const StatusQuickButtonDef kStatusQuickButtonDefs[] = {
    { "leftDock",  QT_TRANSLATE_NOOP("QWoMainWindow", "Left Sidebar"),         "../private/skins/black/layout.png",     true,  true  },
    { "rightDock", QT_TRANSLATE_NOOP("QWoMainWindow", "Right Sidebar"),        "../private/skins/black/layout.png",     true,  true  },
    { "quickCmds", QT_TRANSLATE_NOOP("QWoMainWindow", "Quick Command Bar"),    "../private/skins/black/enter.png",      true,  true  },
    { "cmdInput",  QT_TRANSLATE_NOOP("QWoMainWindow", "Command Input Window"), "../private/skins/black/console.png",    true,  true  },
    { "sessions",  QT_TRANSLATE_NOOP("QWoMainWindow", "Session Manager"),      "../private/skins/black/manage.png",     false, false },
    { "quick",     QT_TRANSLATE_NOOP("QWoMainWindow", "Quick Connect"),     "../private/skins/black/connect.png",    false, false },
    { "local",     QT_TRANSLATE_NOOP("QWoMainWindow", "Local Shell"),       "../private/skins/black/console.png",    false, true  },
    { "serial",    QT_TRANSLATE_NOOP("QWoMainWindow", "SerialPort"),        "../private/skins/black/serialport.png", false, false },
    { "new",       QT_TRANSLATE_NOOP("QWoMainWindow", "New Session"),       "../private/skins/black/add2.png",       false, false },
    { "keys",      QT_TRANSLATE_NOOP("QWoMainWindow", "SSH Keys"),          "../private/skins/black/keyset.png",     false, false },
    { "tunnel",    QT_TRANSLATE_NOOP("QWoMainWindow", "Tunnel"),            "../private/skins/black/magento.png",    false, false },
    { "merge",     QT_TRANSLATE_NOOP("QWoMainWindow", "Merge Tab"),         "../private/skins/black/merge.png",      false, false },
    { "separate",  QT_TRANSLATE_NOOP("QWoMainWindow", "Separate Tabs"),     "../private/skins/black/seperate.png",   false, false },
    { "playbooks", QT_TRANSLATE_NOOP("QWoMainWindow", "Playbooks"),         "../private/skins/black/js.png",         false, false },
    { "tabnav",    QT_TRANSLATE_NOOP("QWoMainWindow", "Prev / Next Tab"),   "../private/skins/black/nodes.png",      false, false }
};

static const int kStatusQuickButtonCount = static_cast<int>(sizeof(kStatusQuickButtonDefs) / sizeof(kStatusQuickButtonDefs[0]));
static const int kStatusQuickButtonsSchemaVersion = 2;

static QStringList defaultStatusQuickButtonKeys()
{
    QStringList keys;
    for(int i = 0; i < kStatusQuickButtonCount; ++i) {
        if(kStatusQuickButtonDefs[i].defaultVisible) {
            keys.append(QString::fromLatin1(kStatusQuickButtonDefs[i].key));
        }
    }
    return keys;
}

static QStringList panelToggleStatusQuickButtonKeys()
{
    QStringList keys;
    for(int i = 0; i < kStatusQuickButtonCount; ++i) {
        if(kStatusQuickButtonDefs[i].isPanelToggle) {
            keys.append(QString::fromLatin1(kStatusQuickButtonDefs[i].key));
        }
    }
    return keys;
}

static QStringList allStatusQuickButtonKeys()
{
    QStringList keys;
    for(int i = 0; i < kStatusQuickButtonCount; ++i) {
        keys.append(QString::fromLatin1(kStatusQuickButtonDefs[i].key));
    }
    return keys;
}

} // namespace

QWoMainWindow::QWoMainWindow(QWidget *parent)
    : QMainWindow(parent)
    , ui(new Ui::QWoMainWindow)
    , m_tabHoverPendingIdx(-1)
    , m_tabHoverSwitchDelayMs(0)
    , m_tabActivityHighlightEnabled(true)
    , m_lastTrayNotifyMs(0)
    , m_quickSeqToken(0)
    , m_lastDisplayDpiX(-1)
    , m_lastDisplayDpiY(-1)
    , m_lastDisplayDpr(0.0)
#ifdef Q_OS_WIN
    , m_winBgBrush(nullptr)
    , m_lastDwmDarkMode(-1)
    , m_winBigIcon(nullptr)
    , m_winSmallIcon(nullptr)
#endif
{
    ui->setupUi(this);
    setMinimumSize(QSize(560, 380));
    setAttribute(Qt::WA_DeleteOnClose);
    setDockOptions(QMainWindow::AnimatedDocks | QMainWindow::AllowTabbedDocks | QMainWindow::AllowNestedDocks);

    setWindowIcon(QWoSetting::appWindowIcon());
    setWindowTitle(tr("FOSTerm"));

    initMenuBar();
    initToolBar();
    initStatusBar();
    initTabShortcuts();

    m_recent = new QWoRecentHistory(this);
    QObject::connect(m_recent, SIGNAL(readyToConnect(QString,int)), this, SLOT(onSessionReadyToConnect(QString,int)));

    m_sessionDock = new QKxDockWidget(tr("Left Sidebar"), this);
    m_sessionDock->setObjectName("Session Manager");
    m_sessionDock->setFloating(false);
    m_sessionDock->setMinimumWidth(160);
    m_sessionDock->setFeatures(QDockWidget::DockWidgetMovable|QDockWidget::DockWidgetClosable);
    m_sessionDock->setAllowedAreas(Qt::LeftDockWidgetArea|Qt::RightDockWidgetArea);
    addDockWidget(Qt::LeftDockWidgetArea, m_sessionDock);
    m_sessions = new QWoSessionList(this);
    m_sessions->bindRecentHistory(m_recent);
    m_sessions->hide();
    m_sessionDock->setVisible(true);
    QObject::connect(m_sessionDock, &QDockWidget::visibilityChanged, this, [=](bool vis) {
        recordManualDockVisibility(m_sessionDock, vis);
        if(m_btnStatusDock) {
            m_btnStatusDock->setChecked(vis);
        }
        updateSftpPanelActiveState();
    });

    m_sftpDock = new QKxDockWidget(tr("Right Sidebar"), this);
    m_sftpDock->setObjectName("SftpPanel");
    m_sftpDock->setFloating(false);
    m_sftpDock->setMinimumWidth(200);
    m_sftpDock->setFeatures(QDockWidget::DockWidgetMovable|QDockWidget::DockWidgetClosable);
    m_sftpDock->setAllowedAreas(Qt::LeftDockWidgetArea|Qt::RightDockWidgetArea);
    addDockWidget(Qt::RightDockWidgetArea, m_sftpDock);
    m_sftpPanel = new QWoSftpSidePanel(this);
    m_sftpPanel->hide();
    m_sftpDock->setVisible(false);
    QObject::connect(m_sftpDock, &QDockWidget::visibilityChanged, this, [=](bool vis) {
        recordManualDockVisibility(m_sftpDock, vis);
        if(m_btnStatusSftpDock) {
            m_btnStatusSftpDock->setChecked(vis);
        }
        if(m_actSftpDock) {
            m_actSftpDock->setChecked(vis);
        }
        updateSftpPanelActiveState();
    });
    QObject::connect(m_sftpPanel, SIGNAL(openSftpTabRequested(QString,int)), this, SLOT(onOpenSftpTabRequested(QString,int)));

    QWoWidget *central = new QWoWidget(this);
    setCentralWidget(central);

    QWidget *tabBarStrip = new QWidget(central);
    tabBarStrip->setObjectName("tabBarStrip");
    tabBarStrip->setFixedHeight(36);
    QHBoxLayout *tabBarLayout = new QHBoxLayout(tabBarStrip);
    tabBarLayout->setContentsMargins(6, 2, 6, 0);
    tabBarLayout->setSpacing(4);

    m_tab = new QWoMainTabBar(tabBarStrip);
    m_tab->setObjectName("mainTabBar");
    m_tab->setMovable(true);
    m_tab->setTabsClosable(true);
    m_tab->setExpanding(false);
    m_tab->setDrawBase(false);
    m_tab->setElideMode(Qt::ElideRight);
    m_tab->setUsesScrollButtons(true);
    m_tab->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
    m_tab->setFocusPolicy(Qt::NoFocus);
    m_tab->setMouseTracking(true);

    m_displayRefreshTimer = new QTimer(this);
    m_displayRefreshTimer->setSingleShot(true);
    QObject::connect(m_displayRefreshTimer, &QTimer::timeout, this, [this]() {
        onDisplayMetricsChanged();
    });

    m_tabHoverSwitchDelayMs = QWoSetting::tabHoverSwitchDelayMs();
    m_tabActivityHighlightEnabled = QWoSetting::tabOutputActivityHighlight();
    m_tabActivityStyle = QWoSetting::tabOutputActivityStyle();
    m_tab->setProperty("tabOutputActivityStyle", m_tabActivityStyle);
    m_tabHoverTimer = new QTimer(this);
    m_tabHoverTimer->setSingleShot(true);
    QObject::connect(m_tabHoverTimer, &QTimer::timeout, this, [this]() {
        int targetIdx = m_tabHoverPendingIdx;
        m_tabHoverPendingIdx = -1;
        if(m_tabHoverSwitchDelayMs <= 0 || m_tab == nullptr || targetIdx < 0 || targetIdx >= m_tab->count()) {
            return;
        }
        if(QApplication::mouseButtons() != Qt::NoButton
           || QApplication::activeModalWidget() != nullptr
           || QApplication::activePopupWidget() != nullptr) {
            return;
        }
        QPoint localPos = m_tab->mapFromGlobal(QCursor::pos());
        if(m_tab->tabAt(localPos) == targetIdx && !isPointOnTabCloseButton(targetIdx, localPos)) {
            if(m_tab->currentIndex() != targetIdx) {
                m_tab->setCurrentIndex(targetIdx);
            }
        }
    });

    m_btnNewTab = new QToolButton(tabBarStrip);
    m_btnNewTab->setFocusPolicy(Qt::NoFocus);
    m_btnNewTab->setObjectName("btnNewTab");
    m_btnNewTab->setIcon(QIcon("../private/skins/black/add2.png"));
    m_btnNewTab->setIconSize(QSize(14, 14));
    m_btnNewTab->setToolTip(tr("Session Manager Tab / Quick Connect (Alt+S / Alt+Q)"));
    m_btnNewTab->setPopupMode(QToolButton::MenuButtonPopup);
    m_btnNewTab->setFixedHeight(28);
    m_newTabMenu = new QMenu(m_btnNewTab);
    QObject::connect(m_newTabMenu, SIGNAL(aboutToShow()), this, SLOT(onNewTabMenuAboutToShow()));
    m_btnNewTab->setMenu(m_newTabMenu);
    QObject::connect(m_btnNewTab, SIGNAL(clicked()), this, SLOT(onOpenSessionManagerTab()));

    tabBarLayout->addWidget(m_tab, 0);
    tabBarLayout->addWidget(m_btnNewTab, 0, Qt::AlignVCenter);
    tabBarLayout->addStretch(1);

    QObject::connect(m_tab, SIGNAL(currentChanged(int)), this, SLOT(onTabCurrentChanged(int)));
    QObject::connect(m_tab, &QTabBar::tabMoved, this, [this](int, int) {
        cancelTabHoverSwitch();
    });
    QObject::connect(m_tab, &QTabBar::tabCloseRequested, this, [this](int) {
        cancelTabHoverSwitch();
    });
    QObject::connect(m_tab, &QTabBar::tabBarClicked, this, [=](int idx) {
        if(idx >= 0) {
            QTimer::singleShot(0, this, [this]() {
                focusActiveTabContent();
            });
        }
    });


    m_shower = new QWoShower(m_tab, this);
    m_shower->bindRecentHistory(m_recent);

    QObject::connect(m_shower, SIGNAL(tabEmpty()), this, SLOT(onShouldAppExit()));
    QObject::connect(m_shower, SIGNAL(openSessionManage()), this, SLOT(onActionSessionManagerTabTriggered()));
    QObject::connect(m_shower, SIGNAL(openQuickConnectRequested()), this, SLOT(onQuickConnect()));
    QObject::connect(m_shower, SIGNAL(activeTargetsChanged(QStringList)), this, SLOT(onActiveTargetsChanged(QStringList)));

    m_centralSplitter = new QSplitter(Qt::Vertical, central);
    m_centralSplitter->setObjectName(QStringLiteral("centralVerticalSplitter"));
    m_centralSplitter->setHandleWidth(4);
    m_centralSplitter->setChildrenCollapsible(false);
    m_centralSplitter->addWidget(m_shower);

    m_cmdInputWidget = new QWoCommandInputWidget(m_centralSplitter);
    bool showCmdInput = QWoSetting::value("commandInput/visible", false).toBool();
    m_cmdInputWidget->setVisible(showCmdInput);
    m_centralSplitter->addWidget(m_cmdInputWidget);
    m_centralSplitter->setStretchFactor(0, 1);
    m_centralSplitter->setStretchFactor(1, 0);
    QObject::connect(m_cmdInputWidget, &QWoCommandInputWidget::sendCommandRequested,
                     this, &QWoMainWindow::onSendCommandInput);
    QObject::connect(m_cmdInputWidget, &QWoCommandInputWidget::sendRawBytesRequested,
                     this, &QWoMainWindow::onSendCommandRawBytes);
    QObject::connect(m_cmdInputWidget, &QWoCommandInputWidget::saveAsQuickCommandRequested,
                     this, &QWoMainWindow::onSaveCommandInputAsQuickCommand);
    QObject::connect(m_cmdInputWidget, &QWoCommandInputWidget::statusHintRequested,
                     this, &QWoMainWindow::showTemporaryStatus);
    QObject::connect(m_cmdInputWidget, &QWoCommandInputWidget::lockTargetsRequested,
                     this, &QWoMainWindow::onLockCommandInputTargets);
    QObject::connect(m_cmdInputWidget, &QWoCommandInputWidget::unlockTargetsRequested,
                     this, &QWoMainWindow::onUnlockCommandInputTargets);
    QObject::connect(m_cmdInputWidget, &QWoCommandInputWidget::focusTerminalRequested,
                     this, &QWoMainWindow::focusActiveTabContent);
    QObject::connect(m_cmdInputWidget, &QWoCommandInputWidget::closeRequested, this, [=]() {
        onToggleCommandInput(false);
    });
    QObject::connect(m_centralSplitter, &QSplitter::splitterMoved, this, [this](int, int) {
        if(m_cmdInputWidget && m_cmdInputWidget->isVisible()) {
            int h = m_cmdInputWidget->height();
            if(h >= 68) {
                QWoSetting::setValue("commandInput/height", h);
            }
        }
    });
    if(m_btnStatusCmdInput) {
        m_btnStatusCmdInput->setChecked(showCmdInput);
    }
    if(m_actCmdInput) {
        m_actCmdInput->setChecked(showCmdInput);
    }

    m_quickCmdBar = new QWoQuickCommandBar(central);
    bool showQuickCmdBar = QWoSetting::value("quickCommandBar/visible", true).toBool();
    m_quickCmdBar->setVisible(showQuickCmdBar);
    QObject::connect(m_quickCmdBar, SIGNAL(sendCommandRequested(QByteArray,bool)),
                     this, SLOT(onSendQuickCommand(QByteArray,bool)));
    QObject::connect(m_quickCmdBar, &QWoQuickCommandBar::sendCommandSequenceRequested,
                     this, &QWoMainWindow::onSendQuickCommandSequence);
    QObject::connect(m_quickCmdBar, &QWoQuickCommandBar::closeRequested, this, [=]() {
        onToggleQuickCommandBar(false);
    });
    if(m_btnStatusQuickCmds) {
        m_btnStatusQuickCmds->setChecked(showQuickCmdBar);
    }
    if(m_actQuickCmdBar) {
        m_actQuickCmdBar->setChecked(showQuickCmdBar);
    }

    QVBoxLayout *layout = new QVBoxLayout(central);
    central->setLayout(layout);
    layout->setSpacing(0);
    layout->setMargin(0);
    setContentsMargins(0,0,0,0);

    layout->addWidget(tabBarStrip);
    layout->addWidget(m_centralSplitter, 1);
    layout->addWidget(m_quickCmdBar);

    QObject::connect(m_sessions, SIGNAL(readyToConnect(QString,int)), this, SLOT(onSessionReadyToConnect(QString,int)));
    QObject::connect(m_sessions, SIGNAL(readyToConnectBatch(QStringList,bool)), this, SLOT(onSessionsReadyToConnect(QStringList,bool)));
    QObject::connect(m_sessions, SIGNAL(openQuickConnectRequested(QString)), this, SLOT(onQuickConnectWithUri(QString)));
    QObject::connect(m_sessions, SIGNAL(openLocalShellRequested()), this, SLOT(onOpenLocalSession()));
    QObject::connect(m_sessions, SIGNAL(openLocalShellWithCommandRequested(QString,QString)), this, SLOT(onOpenLocalShellProfile(QString,QString)));
    QObject::connect(m_sessions, SIGNAL(openSerialPortRequested(QString)), this, SLOT(onOpenSerialPort(QString)));
    QObject::connect(m_sessions, SIGNAL(activateSessionTabRequested(QString)), this, SLOT(onActivateSessionTab(QString)));


    restoreLastState();
    applyThemeWindowSurface();
}

QWoMainWindow::~QWoMainWindow()
{
    if(QCoreApplication::instance()) {
        QCoreApplication::instance()->removeEventFilter(this);
    }
#ifdef Q_OS_WIN
    if(m_winBgBrush != nullptr) {
        ::DeleteObject(reinterpret_cast<HBRUSH>(m_winBgBrush));
        m_winBgBrush = nullptr;
    }
    if(m_winBigIcon != nullptr) {
        if(testAttribute(Qt::WA_WState_Created)) {
            HWND hwnd = reinterpret_cast<HWND>(winId());
            if(hwnd != nullptr
               && reinterpret_cast<void*>(::GetClassLongPtrW(hwnd, GCLP_HICON)) == m_winBigIcon) {
                ::SetClassLongPtrW(hwnd, GCLP_HICON, 0);
            }
        }
        ::DestroyIcon(reinterpret_cast<HICON>(m_winBigIcon));
        m_winBigIcon = nullptr;
    }
    if(m_winSmallIcon != nullptr) {
        if(testAttribute(Qt::WA_WState_Created)) {
            HWND hwnd = reinterpret_cast<HWND>(winId());
            if(hwnd != nullptr
               && reinterpret_cast<void*>(::GetClassLongPtrW(hwnd, GCLP_HICONSM)) == m_winSmallIcon) {
                ::SetClassLongPtrW(hwnd, GCLP_HICONSM, 0);
            }
        }
        ::DestroyIcon(reinterpret_cast<HICON>(m_winSmallIcon));
        m_winSmallIcon = nullptr;
    }
#endif
    delete ui;
    if(m_dlgTunnel) {
        delete m_dlgTunnel;
    }
}

QWoMainWindow *QWoMainWindow::instance()
{
    return qobject_cast<QWoMainWindow*>(QWoApplication::instance()->mainWindow());
}

QWoShower *QWoMainWindow::shower()
{
    return QWoMainWindow::instance()->m_shower;
}

void QWoMainWindow::updateHistory(const QString &target, int type)
{
    if(QWoSshConf::instance()->isTempHost(target)) {
        return;
    }
    m_recent->update(target, type);
}

void QWoMainWindow::closeEvent(QCloseEvent *event)
{
    saveLastState();

    QMessageBox::StandardButton btn = QKxMessageBox::warning(this, tr("Confirm"), tr("Exit Or Not?"), QMessageBox::Ok|QMessageBox::No);
    if(btn == QMessageBox::No) {
        event->setAccepted(false);
        return ;
    }

    QMainWindow::closeEvent(event);
}

void QWoMainWindow::applyThemeWindowSurface()
{
    const QColor bg = QWoTheme::instance()->windowBackgroundColor();
    if(palette().color(QPalette::Window) != bg) {
        QPalette pal = palette();
        pal.setColor(QPalette::Window, bg);
        setPalette(pal);
    }
    if(m_shower) {
        m_shower->setBackgroundColor(bg);
    }
    refreshUpdateBadgeUi();
#ifdef Q_OS_WIN
    if(m_winBgBrush == nullptr || m_winBgBrushColor != bg) {
        if(m_winBgBrush != nullptr) {
            ::DeleteObject(reinterpret_cast<HBRUSH>(m_winBgBrush));
            m_winBgBrush = nullptr;
        }
        m_winBgBrush = reinterpret_cast<void*>(::CreateSolidBrush(RGB(bg.red(), bg.green(), bg.blue())));
        m_winBgBrushColor = bg;
    }
    if(testAttribute(Qt::WA_WState_Created)) {
        const int wantDark = QWoTheme::instance()->isDarkSkin() ? 1 : 0;
        if(m_lastDwmDarkMode != wantDark) {
            HWND hwnd = reinterpret_cast<HWND>(winId());
            if(hwnd != nullptr) {
                QLibrary dwm(QStringLiteral("dwmapi"));
                typedef HRESULT (WINAPI *DwmSetWindowAttributeFn)(HWND, DWORD, LPCVOID, DWORD);
                DwmSetWindowAttributeFn setAttr = reinterpret_cast<DwmSetWindowAttributeFn>(dwm.resolve("DwmSetWindowAttribute"));
                if(setAttr != nullptr) {
                    BOOL useDark = (wantDark != 0) ? TRUE : FALSE;
                    const DWORD kDwmwaUseImmersiveDarkMode = 20;
                    const DWORD kDwmwaUseImmersiveDarkModeBefore20H1 = 19;
                    if(FAILED(setAttr(hwnd, kDwmwaUseImmersiveDarkMode, &useDark, sizeof(useDark)))) {
                        setAttr(hwnd, kDwmwaUseImmersiveDarkModeBefore20H1, &useDark, sizeof(useDark));
                    }
                    ::SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                                   SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
                }
                m_lastDwmDarkMode = wantDark;
            }
        }
        QWoApplication::refreshAllTopLevelTitleBars();
    }
#endif
}

void QWoMainWindow::showEvent(QShowEvent *event)
{
    QMainWindow::showEvent(event);
    if(m_lastDisplayDpiX <= 0) {
        m_lastDisplayDpiX = logicalDpiX();
        m_lastDisplayDpiY = logicalDpiY();
        m_lastDisplayDpr = devicePixelRatioF();
    }
    applyThemeWindowSurface();
    applyWindowsAppIcon();
    bindScreenChangeSignals();
}

void QWoMainWindow::bindScreenChangeSignals()
{
    QWindow *win = windowHandle();
    if(win != nullptr && win != m_connectedWindow) {
        if(m_connectedWindow != nullptr) {
            QObject::disconnect(m_connectedWindow, nullptr, this, nullptr);
        }
        m_connectedWindow = win;
        QObject::connect(win, &QWindow::screenChanged, this, [this](QScreen *) {
            bindScreenChangeSignals();
            scheduleDisplayRefresh(30);
        });
    }
    QScreen *scr = (win != nullptr) ? win->screen() : QGuiApplication::primaryScreen();
    if(scr != nullptr && scr != m_connectedScreen) {
        if(m_connectedScreen != nullptr) {
            QObject::disconnect(m_connectedScreen, nullptr, this, nullptr);
        }
        m_connectedScreen = scr;
        QObject::connect(scr, &QScreen::logicalDotsPerInchChanged, this, [this](qreal) {
            scheduleDisplayRefresh(30);
        });
        QObject::connect(scr, &QScreen::physicalDotsPerInchChanged, this, [this](qreal) {
            scheduleDisplayRefresh(30);
        });
        QObject::connect(scr, &QScreen::geometryChanged, this, [this](const QRect &) {
            scheduleDisplayRefresh(30);
        });
        QObject::connect(scr, &QScreen::availableGeometryChanged, this, [this](const QRect &) {
            scheduleDisplayRefresh(30);
        });
    }
}

void QWoMainWindow::scheduleDisplayRefresh(int delayMs)
{
    if(m_displayRefreshTimer == nullptr) {
        return;
    }
    m_displayRefreshTimer->start(qMax(0, delayMs));
}

void QWoMainWindow::onDisplayMetricsChanged()
{
    const int curDpiX = logicalDpiX();
    const int curDpiY = logicalDpiY();
    const qreal curDpr = devicePixelRatioF();
    const bool dpiChanged = (m_lastDisplayDpiX > 0)
        && (curDpiX != m_lastDisplayDpiX
            || curDpiY != m_lastDisplayDpiY
            || !qFuzzyCompare(curDpr, m_lastDisplayDpr));
    m_lastDisplayDpiX = curDpiX;
    m_lastDisplayDpiY = curDpiY;
    m_lastDisplayDpr = curDpr;

    if(dpiChanged) {
        // Flush Qt 5 QStyleSheetStyle cached font & geometry metrics across all widgets
        // (menu bar, toolbar, buttons, status bar, sidebars, and open dialogs).
        const QString curQss = qApp->styleSheet();
        if(!curQss.isEmpty()) {
            qApp->setStyleSheet(curQss);
        }
        const QWidgetList topWidgets = QApplication::topLevelWidgets();
        for(QWidget *tw : topWidgets) {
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
        if(ui->menuBar != nullptr) {
            ui->menuBar->adjustSize();
        }
        if(ui->mainToolBar != nullptr) {
            ui->mainToolBar->updateGeometry();
        }
        if(ui->statusBar != nullptr) {
            ui->statusBar->updateGeometry();
        }
        if(m_btnUpdateBadge != nullptr && m_btnUpdateBadge->isVisible()) {
            refreshUpdateBadgeUi();
        }
#ifdef Q_OS_WIN
        applyWindowsAppIcon(true);
#endif
    }

    if(auto *mainTab = dynamic_cast<QWoMainTabBar*>(m_tab.data())) {
        mainTab->scheduleLayoutRefresh();
    }
    const QList<QTabBar*> allTabBars = findChildren<QTabBar*>();
    for(QTabBar *tb : allTabBars) {
        if(tb == nullptr || tb == m_tab.data()) {
            continue;
        }
        if(QStyle *st = tb->style()) {
            st->unpolish(tb);
            st->polish(tb);
        }
        QEvent styleEv(QEvent::StyleChange);
        QCoreApplication::sendEvent(tb, &styleEv);
        QEvent fontEv(QEvent::FontChange);
        QCoreApplication::sendEvent(tb, &fontEv);
        tb->updateGeometry();
        tb->update();
    }
    if(m_quickCmdBar != nullptr) {
        m_quickCmdBar->refreshDisplayMetrics();
    }
    const QList<QPointer<QWoTermWidget>> terms = QWoTermWidget::termsAll();
    for(const QPointer<QWoTermWidget> &tw : terms) {
        if(tw != nullptr && tw->termItem() != nullptr) {
            tw->termItem()->refreshDisplayMetrics();
        }
    }
    if(QLayout *lay = layout()) {
        lay->invalidate();
        lay->activate();
    }
    applyThemeWindowSurface();
}

void QWoMainWindow::applyWindowsAppIcon(bool force)
{
#ifdef Q_OS_WIN
    if(!testAttribute(Qt::WA_WState_Created)) {
        return;
    }
    QString styleKey = QWoSetting::appIconStyle().trimmed();
    if(styleKey != QLatin1String("eclipse") && styleKey != QLatin1String("warp")) {
        styleKey = QStringLiteral("default");
    }
    if(!force && m_lastWinIconStyle == styleKey) {
        return;
    }

    HWND hwnd = reinterpret_cast<HWND>(winId());
    if(hwnd == nullptr) {
        return;
    }

    const QString icoPath = QWoSetting::ensureAppIconIcoFile(styleKey);

    const int bigCx = ::GetSystemMetrics(SM_CXICON);
    const int bigCy = ::GetSystemMetrics(SM_CYICON);
    const int smCx = ::GetSystemMetrics(SM_CXSMICON);
    const int smCy = ::GetSystemMetrics(SM_CYSMICON);
    const int reqBigCx = bigCx > 0 ? bigCx : 32;
    const int reqBigCy = bigCy > 0 ? bigCy : 32;
    const int reqSmCx = smCx > 0 ? smCx : 16;
    const int reqSmCy = smCy > 0 ? smCy : 16;

    auto createHiconFallback = [&styleKey](int w, int h) -> HICON {
        QImage img(QWoSetting::appIconResourcePath(styleKey));
        if(img.isNull()) {
            return nullptr;
        }
        QImage argb = img.scaled(w, h, Qt::KeepAspectRatio, Qt::SmoothTransformation)
                         .convertToFormat(QImage::Format_ARGB32);
        BITMAPV5HEADER bi;
        std::memset(&bi, 0, sizeof(bi));
        bi.bV5Size = sizeof(BITMAPV5HEADER);
        bi.bV5Width = argb.width();
        bi.bV5Height = -argb.height(); // top-down DIB
        bi.bV5Planes = 1;
        bi.bV5BitCount = 32;
        bi.bV5Compression = BI_BITFIELDS;
        bi.bV5RedMask   = 0x00FF0000;
        bi.bV5GreenMask = 0x0000FF00;
        bi.bV5BlueMask  = 0x000000FF;
        bi.bV5AlphaMask = 0xFF000000;

        void *bits = nullptr;
        HDC hdc = ::GetDC(nullptr);
        HBITMAP hColor = ::CreateDIBSection(hdc, reinterpret_cast<BITMAPINFO*>(&bi), DIB_RGB_COLORS, &bits, nullptr, 0);
        ::ReleaseDC(nullptr, hdc);
        if(hColor == nullptr || bits == nullptr) {
            if(hColor != nullptr) {
                ::DeleteObject(hColor);
            }
            return nullptr;
        }
        for(int y = 0; y < argb.height(); ++y) {
            std::memcpy(static_cast<uchar*>(bits) + y * argb.width() * 4,
                        argb.constScanLine(y),
                        static_cast<size_t>(argb.width() * 4));
        }
        HBITMAP hMask = ::CreateBitmap(argb.width(), argb.height(), 1, 1, nullptr);
        ICONINFO ii;
        std::memset(&ii, 0, sizeof(ii));
        ii.fIcon = TRUE;
        ii.hbmColor = hColor;
        ii.hbmMask = hMask;
        HICON hIcon = ::CreateIconIndirect(&ii);
        ::DeleteObject(hColor);
        if(hMask != nullptr) {
            ::DeleteObject(hMask);
        }
        return hIcon;
    };

    HICON newBig = nullptr;
    HICON newSmall = nullptr;
    if(!icoPath.isEmpty()) {
        const std::wstring icoW = icoPath.toStdWString();
        newBig = reinterpret_cast<HICON>(
            ::LoadImageW(nullptr, icoW.c_str(), IMAGE_ICON, reqBigCx, reqBigCy, LR_LOADFROMFILE));
        newSmall = reinterpret_cast<HICON>(
            ::LoadImageW(nullptr, icoW.c_str(), IMAGE_ICON, reqSmCx, reqSmCy, LR_LOADFROMFILE));
    }
    if(newBig == nullptr) {
        newBig = createHiconFallback(reqBigCx, reqBigCy);
    }
    if(newSmall == nullptr) {
        newSmall = createHiconFallback(reqSmCx, reqSmCy);
    }

    if(newBig != nullptr) {
        ::SendMessageW(hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(newBig));
        ::SetClassLongPtrW(hwnd, GCLP_HICON, reinterpret_cast<LONG_PTR>(newBig));
        if(m_winBigIcon != nullptr) {
            ::DestroyIcon(reinterpret_cast<HICON>(m_winBigIcon));
        }
        m_winBigIcon = reinterpret_cast<void*>(newBig);
    }
    if(newSmall != nullptr) {
        ::SendMessageW(hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(newSmall));
        ::SetClassLongPtrW(hwnd, GCLP_HICONSM, reinterpret_cast<LONG_PTR>(newSmall));
        if(m_winSmallIcon != nullptr) {
            ::DestroyIcon(reinterpret_cast<HICON>(m_winSmallIcon));
        }
        m_winSmallIcon = reinterpret_cast<void*>(newSmall);
    }

    // Update Windows Shell taskbar properties so Win10/11 taskbar renders the selected .ico
    if(!icoPath.isEmpty()) {
        QLibrary shell32(QStringLiteral("shell32"));
        typedef HRESULT (WINAPI *SHGetPropertyStoreForWindowFn)(HWND, REFIID, void**);
        SHGetPropertyStoreForWindowFn getPropStore =
            reinterpret_cast<SHGetPropertyStoreForWindowFn>(shell32.resolve("SHGetPropertyStoreForWindow"));
        if(getPropStore != nullptr) {
            static const GUID kIidPropertyStore = {
                0x886d8eeb, 0x8cf2, 0x4446, { 0x8d, 0x02, 0xcd, 0xba, 0x1d, 0xbd, 0xcf, 0x99 }
            };
            IPropertyStore *store = nullptr;
            if(SUCCEEDED(getPropStore(hwnd, kIidPropertyStore, reinterpret_cast<void**>(&store))) && store != nullptr) {
                static const GUID kFmtAppUserModel = {
                    0x9F4C2855, 0x9F79, 0x4B39, { 0xA8, 0xD0, 0xE1, 0xD4, 0x2D, 0xE1, 0xD5, 0xF3 }
                };
                const PROPERTYKEY kPkeyRelaunchCmd     = { kFmtAppUserModel, 2 };
                const PROPERTYKEY kPkeyRelaunchIcon    = { kFmtAppUserModel, 3 };
                const PROPERTYKEY kPkeyRelaunchDisplay = { kFmtAppUserModel, 4 };
                const PROPERTYKEY kPkeyAppUserModelId  = { kFmtAppUserModel, 5 };

                auto setPropString = [](IPropertyStore *s, const PROPERTYKEY &pk, const QString &val) {
                    PROPVARIANT pv;
                    PropVariantInit(&pv);
                    const std::wstring w = val.toStdWString();
                    const size_t bytes = (w.size() + 1) * sizeof(wchar_t);
                    wchar_t *buf = static_cast<wchar_t*>(::CoTaskMemAlloc(bytes));
                    if(buf != nullptr) {
                        std::memcpy(buf, w.c_str(), bytes);
                        pv.vt = VT_LPWSTR;
                        pv.pwszVal = buf;
                        s->SetValue(pk, pv);
                        ::CoTaskMemFree(buf);
                    }
                };

                const QString exePath = QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
                setPropString(store, kPkeyAppUserModelId, QStringLiteral("FOSTerm.App"));
                setPropString(store, kPkeyRelaunchIcon, icoPath + QStringLiteral(",0"));
                setPropString(store, kPkeyRelaunchDisplay, QStringLiteral("FOSTerm"));
                setPropString(store, kPkeyRelaunchCmd, QStringLiteral("\"") + exePath + QStringLiteral("\""));
                store->Commit();
                store->Release();
            }
        }
    }

    // Do not call ITaskbarList::DeleteTab/AddTab on an already-visible window:
    // on Windows 10 Explorer that breaks taskbar click-to-minimize/restore state.
    m_lastWinIconStyle = styleKey;
#else
    Q_UNUSED(force);
#endif
}

void QWoMainWindow::changeEvent(QEvent *event)
{
    QMainWindow::changeEvent(event);
    if(event != nullptr && (event->type() == QEvent::StyleChange || event->type() == QEvent::PaletteChange)) {
        applyThemeWindowSurface();
    }
}

bool QWoMainWindow::event(QEvent *event)
{
    if(event != nullptr && event->type() == QEvent::ScreenChangeInternal) {
        const bool handled = QMainWindow::event(event);
        bindScreenChangeSignals();
        scheduleDisplayRefresh(0);
        return handled;
    }
    return QMainWindow::event(event);
}

#ifdef Q_OS_WIN
#ifndef WM_DPICHANGED
#define WM_DPICHANGED 0x02E0
#endif
bool QWoMainWindow::nativeEvent(const QByteArray &eventType, void *message, long *result)
{
    if(eventType == "windows_generic_MSG" && message != nullptr) {
        MSG *msg = static_cast<MSG*>(message);
        if(msg->message == WM_DPICHANGED || msg->message == WM_DISPLAYCHANGE) {
            scheduleDisplayRefresh(50);
        }
        if(msg->message == WM_ERASEBKGND) {
            HDC hdc = reinterpret_cast<HDC>(msg->wParam);
            if(hdc != nullptr) {
                const QColor bg = QWoTheme::instance()->windowBackgroundColor();
                if(m_winBgBrush == nullptr || m_winBgBrushColor != bg) {
                    if(m_winBgBrush != nullptr) {
                        ::DeleteObject(reinterpret_cast<HBRUSH>(m_winBgBrush));
                        m_winBgBrush = nullptr;
                    }
                    m_winBgBrush = reinterpret_cast<void*>(::CreateSolidBrush(RGB(bg.red(), bg.green(), bg.blue())));
                    m_winBgBrushColor = bg;
                }
                RECT rc;
                if(m_winBgBrush != nullptr && ::GetClientRect(msg->hwnd, &rc)) {
                    ::FillRect(hdc, &rc, reinterpret_cast<HBRUSH>(m_winBgBrush));
                }
            }
            if(result != nullptr) {
                *result = 1;
            }
            return true;
        }
    }
    return QMainWindow::nativeEvent(eventType, message, result);
}
#endif


void QWoMainWindow::onNewSession()
{
    QWoSessionProperty dlg(this);
    QObject::connect(&dlg, SIGNAL(readyToConnect(QString,int)), this, SLOT(onSessionReadyToConnect(QString,int)));
    int retVal = dlg.exec();
    if(retVal == QWoSessionProperty::Save || retVal == QWoSessionProperty::Connect) {
        QWoHostListModel::instance()->refreshList();
    }
}

void QWoMainWindow::onQuickConnect()
{
    onQuickConnectWithUri(QString());
}

void QWoMainWindow::onQuickConnectWithUri(const QString &uri)
{
    QWoQuickConnectDialog dlg(this);
    if(!uri.isEmpty()) {
        dlg.setInitialInput(uri);
    }
    QObject::connect(&dlg, SIGNAL(readyToConnect(QString,int)), this, SLOT(onSessionReadyToConnect(QString,int)));
    QObject::connect(&dlg, SIGNAL(openLocalShellRequested()), this, SLOT(onOpenLocalSession()));
    QObject::connect(&dlg, SIGNAL(openLocalShellWithCommandRequested(QString,QString)), this, SLOT(onOpenLocalShellProfile(QString,QString)));
    QObject::connect(&dlg, SIGNAL(openSerialPortRequested(QString)), this, SLOT(onOpenSerialPort(QString)));
    dlg.exec();
}

void QWoMainWindow::onQuickConnectWithProtocol(int openType)
{
    if(openType == EOT_PTY) {
        onOpenLocalSession();
        return;
    }
    QWoQuickConnectDialog dlg(this);
    dlg.setProtocol(openType);
    QObject::connect(&dlg, SIGNAL(readyToConnect(QString,int)), this, SLOT(onSessionReadyToConnect(QString,int)));
    QObject::connect(&dlg, SIGNAL(openLocalShellRequested()), this, SLOT(onOpenLocalSession()));
    QObject::connect(&dlg, SIGNAL(openLocalShellWithCommandRequested(QString,QString)), this, SLOT(onOpenLocalShellProfile(QString,QString)));
    QObject::connect(&dlg, SIGNAL(openSerialPortRequested(QString)), this, SLOT(onOpenSerialPort(QString)));
    dlg.exec();
}

void QWoMainWindow::onOpenSessionManagerTab()
{
    m_shower->openSessionManagerTab(false);
}

void QWoMainWindow::onJavascriptRunner()
{

}

void QWoMainWindow::onOpenRemoteSession()
{
    QWoSessionManage dlg(this);
    QObject::connect(&dlg, SIGNAL(readyToConnect(QString,int)), this, SLOT(onSessionReadyToConnect(QString,int)));
    QObject::connect(&dlg, SIGNAL(readyToConnect(QStringList,bool)), this, SLOT(onSessionsReadyToConnect(QStringList,bool)));
    int retVal = dlg.exec();
    if(retVal == QWoSessionProperty::Save || retVal == QWoSessionProperty::Connect) {
        QWoHostListModel::instance()->refreshList();
    }
}

void QWoMainWindow::onOpenLocalSession()
{
    m_shower->openLocalShell();
}

void QWoMainWindow::onOpenLocalShellProfile(const QString &command, const QString &title)
{
    m_shower->openLocalShell(command, title);
}

void QWoMainWindow::onOpenSerialPort(const QString &portName)
{
    m_shower->openSerialPort(portName);
}

void QWoMainWindow::onLayout()
{
    if(m_sessionDock == nullptr) {
        return;
    }
    bool show = !m_sessionDock->isVisible();
    m_sessionDock->setVisible(show);
    if(show && m_sessionDock->width() < 200) {
        resizeDocks(QList<QDockWidget*>() << m_sessionDock, QList<int>() << 265, Qt::Horizontal);
    }
}

void QWoMainWindow::onToggleSftpDock()
{
    if(m_sftpDock == nullptr) {
        return;
    }
    bool show = !m_sftpDock->isVisible();
    m_sftpDock->setVisible(show);
    if(show && m_sftpDock->width() < 220) {
        resizeDocks(QList<QDockWidget*>() << m_sftpDock, QList<int>() << 300, Qt::Horizontal);
    }
}

void QWoMainWindow::onEditConfig()
{
    QString cfg = QDir::cleanPath(QApplication::applicationDirPath() + "/../");
    QDesktopServices::openUrl(QUrl(cfg, QUrl::TolerantMode));
}

void QWoMainWindow::onSessionReadyToConnect(const QString &target, int type)
{
    switch (type) {
    case EOT_SSH:
        m_shower->openSsh(target);        
        break;
    case EOT_SFTP:
        m_shower->openSftp(target);
        break;
    case EOT_TELNET:
        m_shower->openTelnet(target);
        break;
    case EOT_RLOGIN:
        m_shower->openRLogin(target);
        break;
    case EOT_MSTSC:
        m_shower->openMstsc(target);
        break;
    case EOT_VNC:
        m_shower->openVnc(target);
        break;
    case EOT_WEB:
        m_shower->openWebSession(target);
        break;
    case EOT_SERIALPORT:
        m_shower->openSerialSession(target);
        break;
    case EOT_PTY:
        m_shower->openLocalShell();
        break;
    default:
        break;
    }
}

void QWoMainWindow::onSessionsReadyToConnect(const QStringList &targets, bool samePage)
{
    if(samePage) {
        m_shower->openTargetsInSameTab(targets);
    }else{
        m_shower->openTargetsInDifferentTabs(targets);
    }
}

void QWoMainWindow::onActivateSessionTab(const QString &target)
{
    m_shower->activateTabByTarget(target);
}

void QWoMainWindow::onActiveTargetsChanged(const QStringList &targets)
{
    if(m_sessions) {
        m_sessions->setActiveTargets(targets);
    }
    syncSidebarSftpSession();
    syncQuickCommandBarSession();
    updateStatusBarInfo();
}

void QWoMainWindow::onOpenSftpTabRequested(const QString &target, int gid)
{
    if(m_shower && !target.isEmpty()) {
        m_shower->openSftp(target, gid);
    }
}

void QWoMainWindow::onActiveSshPathChanged(const QString &target, int gid, const QString &path)
{
    if(m_sftpPanel) {
        m_sftpPanel->syncActiveSshPath(target, gid, path);
    }
}

QDockWidget *QWoMainWindow::activeSftpDock() const
{
    if(m_rightSideContainer && m_sftpDock
       && m_rightSideContainer->currentPanelId() == QLatin1String("sftp")) {
        return m_sftpDock.data();
    }
    if(m_leftSideContainer && m_sessionDock
       && m_leftSideContainer->currentPanelId() == QLatin1String("sftp")) {
        return m_sessionDock.data();
    }
    return nullptr;
}

void QWoMainWindow::recordManualDockVisibility(QDockWidget *dock, bool vis)
{
    if(m_applyingTabDockState || dock == nullptr || !isVisible() || isMinimized()) {
        return;
    }
    QWoShowerWidget *w = activeShowerWidget();
    const bool isSshTab = (qobject_cast<QWoSshTermWidgetImpl*>(w) != nullptr);
    if(m_perTabSidebarState && w != nullptr) {
        const bool isNew = !m_tabDockStates.contains(w);
        TabDockState &st = m_tabDockStates[w];
        if(isNew) {
            QObject::connect(w, &QObject::destroyed, this, [this, w]() {
                m_tabDockStates.remove(w);
            }, Qt::UniqueConnection);
        }
        if(dock == m_sessionDock) {
            st.hasLeft = true;
            st.leftVisible = vis;
        }else if(dock == m_sftpDock) {
            st.hasRight = true;
            st.rightVisible = vis;
        }
    }
    if(dock == activeSftpDock()) {
        if(isSshTab) {
            m_defaultSftpDockVisible = vis;
        }
    }else if(dock == m_sessionDock) {
        m_defaultLeftDockVisible = vis;
    }else if(dock == m_sftpDock) {
        m_defaultRightDockVisible = vis;
    }
}

void QWoMainWindow::applyDockStateForCurrentTab()
{
    QWoShowerWidget *w = activeShowerWidget();
    const bool isSshTab = (qobject_cast<QWoSshTermWidgetImpl*>(w) != nullptr);
    QDockWidget *sftpDock = activeSftpDock();

    bool wantLeft = (sftpDock == m_sessionDock)
        ? (isSshTab ? m_defaultSftpDockVisible : false)
        : m_defaultLeftDockVisible;
    bool wantRight = (sftpDock == m_sftpDock)
        ? (isSshTab ? m_defaultSftpDockVisible : false)
        : m_defaultRightDockVisible;

    if(m_perTabSidebarState && w != nullptr) {
        const bool isNew = !m_tabDockStates.contains(w);
        TabDockState &st = m_tabDockStates[w];
        if(isNew) {
            QObject::connect(w, &QObject::destroyed, this, [this, w]() {
                m_tabDockStates.remove(w);
            }, Qt::UniqueConnection);
        }
        if(!st.hasLeft) {
            st.leftVisible = wantLeft;
            st.hasLeft = true;
        }
        if(!st.hasRight) {
            st.rightVisible = wantRight;
            st.hasRight = true;
        }
        wantLeft = st.leftVisible;
        wantRight = st.rightVisible;
    }

    m_applyingTabDockState = true;
    if(m_sessionDock && m_sessionDock->isVisible() != wantLeft) {
        m_sessionDock->setVisible(wantLeft);
    }
    if(m_sftpDock && m_sftpDock->isVisible() != wantRight) {
        m_sftpDock->setVisible(wantRight);
    }
    m_applyingTabDockState = false;
}

void QWoMainWindow::syncSidebarSftpSession()
{
    if(m_sftpPanel == nullptr) {
        return;
    }
    QWoShowerWidget *w = activeShowerWidget();
    QWoSshTermWidgetImpl *sshImpl = qobject_cast<QWoSshTermWidgetImpl*>(w);
    applyDockStateForCurrentTab();
    if(sshImpl == nullptr) {
        m_sftpPanel->setActiveSshSession(QString(), 0, nullptr);
        return;
    }
    QObject::connect(sshImpl, SIGNAL(activePathChanged(QString,int,QString)),
                     this, SLOT(onActiveSshPathChanged(QString,int,QString)),
                     Qt::UniqueConnection);
    QWoSshTermWidget *sshTerm = qobject_cast<QWoSshTermWidget*>(activeTermWidget());
    QString target = sshTerm ? sshTerm->target() : sshImpl->targetName();
    int gid = sshTerm ? sshTerm->gid() : sshImpl->gid();
    QObject *owner = sshTerm ? static_cast<QObject*>(sshTerm) : static_cast<QObject*>(sshImpl);
    bool sshConnected = sshTerm
        ? (sshTerm->connectionState() == QWoTermWidget::ECS_Connected)
        : (sshImpl->tabConnectionState() == QWoShowerWidget::eTabStateConnected);
    m_sftpPanel->setActiveSshSession(target, gid, owner, sshConnected);
}

void QWoMainWindow::syncQuickCommandBarSession()
{
    if(m_quickCmdBar != nullptr) {
        m_quickCmdBar->setActiveTerminal(activeShowerWidget(), activeTermWidget());
    }
}

void QWoMainWindow::onAppStart()
{
    {
        if(!checkAdminLogin()) {
            QCoreApplication::quit();
            return;
        }
    }
    {
        //check target
        QStringList argvs = QApplication::arguments();
        argvs.takeFirst();
        QString target;
        QString type;
        for(int i = 0; i < argvs.count(); i++){
            QString argv = argvs.at(i);
            if(argv.startsWith("--target=")){
                target = argv.mid(9);
            }else if(argv.startsWith("--type=")) {
                type = argv.mid(7);
            }
        }
        if(!target.isEmpty()){
            HostInfo hi = QWoSshConf::instance()->find(target);
            if(hi.isValid()){
                switch(hi.type) {
                case SshWithSftp:
                    if(type == "sftp") {
                        m_shower->openSftp(target);
                    }else{
                        m_shower->openSsh(target);
                    }
                    break;
                case SftpOnly:
                    m_shower->openSftp(target);
                    break;
                case Telnet:
                    m_shower->openTelnet(target);
                    break;
                case RLogin:
                    m_shower->openRLogin(target);
                    break;
                case SerialPort:
                    m_shower->openSerialSession(target);
                    break;
                case Mstsc:
                    m_shower->openMstsc(target);
                    break;
                case Vnc:
                    m_shower->openVnc(target);
                    break;
                case WebBrowser:
                    m_shower->openWebSession(target);
                    break;
                }
            }
        }
    }

    if(m_shower && m_shower->tabCount() == 0 && QWoSetting::restoreTabsOnStartup()) {
        const QByteArray savedTabs = QWoSetting::value("startup/lastTabs").toString().toUtf8();
        const int savedActiveIdx = QWoSetting::value("startup/lastActiveTabIndex", -1).toInt();
        if(!savedTabs.isEmpty()) {
            m_shower->restoreOpenTabs(savedTabs, savedActiveIdx);
        }
    }
    if(QWoSetting::localTerminalOnAppStart() && !m_shower->hasDefaultLocalShell()) {
        QMetaObject::invokeMethod(this, "onOpenLocalSession", Qt::QueuedConnection);
    }
    if(QWoSetting::serialportOnAppStart()) {
        QMetaObject::invokeMethod(this, "onOpenSerialPort", Qt::QueuedConnection);
    }
    if(m_shower->tabCount() == 0 && QWoSetting::showSessionManagerOnStartup()) {
        QMetaObject::invokeMethod(this, "onOpenSessionManagerTab", Qt::QueuedConnection);
    }

    if(QWoSetting::allowToSetWindowOpacity()) {
        bool turnOn = QWoSetting::windownOpacityEnable();
        int level = QWoSetting::windownOpacity();
        resetWindowOpacity(turnOn, level);
    }

    if(QWoSetting::autoCheckUpdateOnStartup()) {
        QTimer::singleShot(3000, this, SLOT(onAutoCheckUpdate()));
    }

    //QMetaObject::invokeMethod(this, "onActionTTYOptionsTriggered", Qt::QueuedConnection);
}


void QWoMainWindow::onShouldAppExit()
{
    if(m_shower->tabCount()) {
        return;
    }
    saveLastState();
    QApplication::exit();
}

void QWoMainWindow::onButtonAssistClicked(QToolButton *btn)
{
    QRect rt = btn->rect();
    QPoint pt = btn->mapToGlobal(rt.bottomLeft());
    QMenu menu(this);
    menu.addAction(QIcon("../private/skins/black/manage.png"), tr("Session Manager Tab"), this, SLOT(onOpenSessionManagerTab()));
    menu.addAction(QIcon("../private/skins/black/connect.png"), tr("Quick Connect..."), this, SLOT(onQuickConnect()));
    menu.addSeparator();
    menu.addAction(QIcon("../private/skins/black/nodes.png"), tr("Open remote session dialog"), this, SLOT(onOpenRemoteSession()));
    menu.addAction(QIcon("../private/skins/black/console.png"), tr("Open local session"), this, SLOT(onOpenLocalSession()));
    menu.addAction(QIcon("../private/skins/black/serialport.png"), tr("Open serialport session"), this, SLOT(onOpenSerialPort()));
    menu.exec(pt);
}

void QWoMainWindow::onQuickConnectAssistClicked(QToolButton *btn)
{
    QRect rt = btn->rect();
    QPoint pt = btn->mapToGlobal(rt.bottomLeft());
    QMenu menu(this);
    menu.addAction(QIcon("../private/skins/black/connect.png"), tr("Quick Connect... (Alt+Q)"), this, SLOT(onQuickConnect()));
    menu.addAction(QIcon("../private/skins/black/manage.png"), tr("Session Manager Tab (Alt+S)"), this, [=]() {
        m_shower->openSessionManagerTab(true);
    });
    menu.addSeparator();
    menu.addAction(QIcon("../private/skins/black/ssh2.png"), tr("Quick SSH..."), this, [=]() { onQuickConnectWithProtocol(EOT_SSH); });
    menu.addAction(QIcon("../private/skins/black/sftp.png"), tr("Quick SFTP..."), this, [=]() { onQuickConnectWithProtocol(EOT_SFTP); });
    menu.addAction(QIcon("../private/skins/black/telnet.png"), tr("Quick Telnet..."), this, [=]() { onQuickConnectWithProtocol(EOT_TELNET); });
    menu.addAction(QIcon("../private/skins/black/rlogin.png"), tr("Quick RLogin..."), this, [=]() { onQuickConnectWithProtocol(EOT_RLOGIN); });
    menu.addAction(QIcon("../private/skins/black/mstsc2.png"), tr("Quick RDP..."), this, [=]() { onQuickConnectWithProtocol(EOT_MSTSC); });
    menu.addAction(QIcon("../private/skins/black/vnc2.png"), tr("Quick VNC..."), this, [=]() { onQuickConnectWithProtocol(EOT_VNC); });
    menu.addAction(QIcon("../private/skins/black/serialport.png"), tr("Quick SerialPort..."), this, [=]() { onQuickConnectWithProtocol(EOT_SERIALPORT); });
    menu.addAction(QIcon("../private/skins/black/console.png"), tr("Local Shell"), this, SLOT(onOpenLocalSession()));
#ifdef FOSTERM_ENABLE_WEBVIEW2
    menu.addAction(QIcon("../private/skins/black/link.png"), tr("New Browser Tab"), this, [=]() {
        m_shower->openWebBrowser();
    });
#endif

    QVariantList hist = QWoSetting::quickConnectHistory();
    if(!hist.isEmpty()) {
        menu.addSeparator();
        QMenu *histMenu = menu.addMenu(QIcon("../private/skins/black/history.png"), tr("Recent Quick Connects"));
        int maxItems = qMin(hist.size(), 10);
        for(int i = 0; i < maxItems; ++i) {
            QVariantMap entry = hist.at(i).toMap();
            int openType = entry.value("openType", EOT_SSH).toInt();
            QString label = entry.value("display").toString();
            if(label.isEmpty()) {
                label = entry.value("host").toString();
            }
            histMenu->addAction(QIcon(QWoQuickConnectWidget::protocolIconPath(openType)), label, this, [=]() {
                QWoQuickConnectDialog dlg(this);
                dlg.populateFromHistoryEntry(entry);
                QObject::connect(&dlg, SIGNAL(readyToConnect(QString,int)), this, SLOT(onSessionReadyToConnect(QString,int)));
                QObject::connect(&dlg, SIGNAL(openLocalShellRequested()), this, SLOT(onOpenLocalSession()));
                QObject::connect(&dlg, SIGNAL(openLocalShellWithCommandRequested(QString,QString)), this, SLOT(onOpenLocalShellProfile(QString,QString)));
                QObject::connect(&dlg, SIGNAL(openSerialPortRequested(QString)), this, SLOT(onOpenSerialPort(QString)));
                dlg.exec();
            });
        }
    }
    menu.exec(pt);
}

void QWoMainWindow::onNewTabMenuAboutToShow()
{
    if(m_newTabMenu == nullptr) {
        return;
    }
    m_newTabMenu->clear();
    m_newTabMenu->addAction(QIcon("../private/skins/black/connect.png"), tr("Quick Connect... (Alt+Q)"), this, SLOT(onQuickConnect()));
    m_newTabMenu->addAction(QIcon("../private/skins/black/manage.png"), tr("Session Manager Tab (Alt+S)"), this, SLOT(onOpenSessionManagerTab()));
    m_newTabMenu->addAction(QIcon("../private/skins/black/add2.png"), tr("New Session... (Alt+N)"), this, SLOT(onNewSession()));
    m_newTabMenu->addSeparator();
    m_newTabMenu->addAction(QIcon("../private/skins/black/console.png"), tr("Local Shell (Alt+L)"), this, SLOT(onOpenLocalSession()));
    QMenu *localShellSub = m_newTabMenu->addMenu(QIcon("../private/skins/black/console.png"), tr("Local Shell / WSL"));
    populateLocalShellMenu(localShellSub);
    m_newTabMenu->addAction(QIcon("../private/skins/black/serialport.png"), tr("SerialPort"), this, SLOT(onOpenSerialPort()));

    QStringList favs = QWoSetting::favoriteSessions();
    if(!favs.isEmpty()) {
        m_newTabMenu->addSeparator();
        QMenu *favMenu = m_newTabMenu->addMenu(QIcon("../private/skins/black/mark.png"), tr("Favorites"));
        for(int i = 0; i < favs.size(); ++i) {
            HostInfo hi = QWoSshConf::instance()->find(favs.at(i));
            if(!hi.isValid()) {
                continue;
            }
            int openType = QWoQuickConnectWidget::hostTypeToOpenType(hi.type);
            favMenu->addAction(QIcon(QWoQuickConnectWidget::protocolIconPath(openType)), hi.name, this, [=]() {
                onSessionReadyToConnect(hi.name, openType);
            });
        }
    }

    if(m_recent && !m_recent->recentList().isEmpty()) {
        QMenu *recMenu = m_newTabMenu->addMenu(QIcon("../private/skins/black/history.png"), tr("Recent Sessions"));
        m_recent->buildMenu(recMenu);
    }
}

void QWoMainWindow::onRecentMenuAboutToShow()
{
    QMenu *menu = qobject_cast<QMenu*>(sender());
    menu->clear();
    menu->addAction(tr("Clear all"), m_recent, SLOT(onClearAll()));
    menu->addSeparator();
    m_recent->buildMenu(menu);
}

void QWoMainWindow::onTabMergeButtonClicked()
{
    if(m_tab->count() == 0) {
        QKxMessageBox::information(this, tr("Merge information"), tr("No tabs to merge."));
        return;
    }
    m_shower->mergeFromRightTab();
}

void QWoMainWindow::onTabSeperateButtonClicked()
{
    m_shower->seperateToRightTab();
}

void QWoMainWindow::onTabCurrentChanged(int idx)
{
    cancelTabHoverSwitch();
    clearTabNotificationBadge(idx);
    clearTabOutputActivity(idx);
    syncSidebarSftpSession();
    syncQuickCommandBarSession();
    updateStatusBarInfo();
    QTimer::singleShot(0, this, [this]() {
        focusActiveTabContent();
    });
}

void QWoMainWindow::clearTabNotificationBadge(int idx)
{
    if(m_tab == nullptr || idx < 0 || idx >= m_tab->count()) {
        return;
    }
    QWoShowerWidget *sw = m_tab->tabData(idx).value<QWoShowerWidget*>();
    if(sw) {
        auto it = m_notifiedTabs.find(sw);
        if(it != m_notifiedTabs.end()) {
            QObject::disconnect(it.value());
            m_notifiedTabs.erase(it);
            QString txt = m_tab->tabText(idx);
            const QString prefix = QString(QChar(0x25CF)) + QLatin1Char(' ');
            if(txt.startsWith(prefix)) {
                m_tab->setTabText(idx, txt.mid(prefix.length()));
            }
            refreshTabVisualState(idx);
        }
    }
}

void QWoMainWindow::clearTabOutputActivity(int idx)
{
    if(m_tab == nullptr || idx < 0 || idx >= m_tab->count()) {
        return;
    }
    QWoShowerWidget *sw = m_tab->tabData(idx).value<QWoShowerWidget*>();
    if(sw) {
        auto it = m_activityTabs.find(sw);
        if(it != m_activityTabs.end()) {
            QObject::disconnect(it.value());
            m_activityTabs.erase(it);
            refreshTabVisualState(idx);
        }
    }
}

void QWoMainWindow::clearAllTabOutputActivity()
{
    if(m_activityTabs.isEmpty()) {
        return;
    }
    for(auto it = m_activityTabs.begin(); it != m_activityTabs.end(); ++it) {
        QObject::disconnect(it.value());
    }
    m_activityTabs.clear();
    if(m_tab != nullptr) {
        for(int i = 0; i < m_tab->count(); ++i) {
            refreshTabVisualState(i);
        }
    }
}

void QWoMainWindow::markTabOutputActivity(QWoShowerWidget *tabOwner)
{
    if(!m_tabActivityHighlightEnabled || m_tab == nullptr || tabOwner == nullptr) {
        return;
    }
    if(m_activityTabs.contains(tabOwner)) {
        return;
    }
    if(tabOwner->tabConnectionState() == QWoShowerWidget::eTabStateDisconnected) {
        return;
    }
    int tabIdx = -1;
    for(int i = 0; i < m_tab->count(); ++i) {
        if(m_tab->tabData(i).value<QWoShowerWidget*>() == tabOwner) {
            tabIdx = i;
            break;
        }
    }
    if(tabIdx < 0 || tabIdx == m_tab->currentIndex()) {
        return;
    }
    QMetaObject::Connection conn = QObject::connect(tabOwner, &QObject::destroyed, this, [this](QObject *obj) {
        m_activityTabs.remove(obj);
    });
    m_activityTabs.insert(tabOwner, conn);
    refreshTabVisualState(tabIdx);
}

bool QWoMainWindow::isTabOutputActive(QWoShowerWidget *tabOwner) const
{
    return tabOwner != nullptr && m_activityTabs.contains(tabOwner);
}

void QWoMainWindow::ensureTabStatusIcons()
{
    if(!m_icoTabConnected.isNull()) {
        return;
    }
    m_icoTabConnecting = makeTabStatusDotIcon(QColor(QStringLiteral("#E5A93C")),
                                              QColor(QStringLiteral("#B8801C")));
    m_icoTabConnected = makeTabStatusDotIcon(QColor(QStringLiteral("#3FB950")),
                                             QColor(QStringLiteral("#238636")));
    m_icoTabPartialDisconnected = makeTabStatusDotIcon(QColor(QStringLiteral("#F0883E")),
                                                       QColor(QStringLiteral("#BD5E1C")));
    m_icoTabDisconnected = makeTabStatusDotIcon(QColor(QStringLiteral("#E5534B")),
                                                QColor(QStringLiteral("#B6322B")));
}

void QWoMainWindow::refreshTabVisualState(QWoShowerWidget *tabOwner)
{
    if(m_tab == nullptr || tabOwner == nullptr) {
        return;
    }
    for(int i = 0; i < m_tab->count(); ++i) {
        if(m_tab->tabData(i).value<QWoShowerWidget*>() == tabOwner) {
            refreshTabVisualState(i);
            if(tabOwner == activeShowerWidget() && qobject_cast<QWoSshTermWidgetImpl*>(tabOwner) != nullptr) {
                syncSidebarSftpSession();
            }
            return;
        }
    }
}

void QWoMainWindow::refreshTabVisualState(int idx)
{
    if(m_tab == nullptr || idx < 0 || idx >= m_tab->count()) {
        return;
    }
    QWoShowerWidget *sw = m_tab->tabData(idx).value<QWoShowerWidget*>();
    if(sw == nullptr) {
        return;
    }

    const QWoShowerWidget::ETabConnectionState connState = sw->tabConnectionState();
    if(connState != QWoShowerWidget::eTabStateNone) {
        ensureTabStatusIcons();
        switch(connState) {
        case QWoShowerWidget::eTabStateConnecting:
            m_tab->setTabIcon(idx, m_icoTabConnecting);
            break;
        case QWoShowerWidget::eTabStateConnected:
            m_tab->setTabIcon(idx, m_icoTabConnected);
            break;
        case QWoShowerWidget::eTabStatePartialDisconnected:
            m_tab->setTabIcon(idx, m_icoTabPartialDisconnected);
            break;
        case QWoShowerWidget::eTabStateDisconnected:
            m_tab->setTabIcon(idx, m_icoTabDisconnected);
            break;
        case QWoShowerWidget::eTabStateNone:
        default:
            break;
        }
    }

    const bool hasNotif = isTabNotified(sw);
    const bool showOutputActivity =
        (connState != QWoShowerWidget::eTabStateDisconnected
         && connState != QWoShowerWidget::eTabStatePartialDisconnected
         && (isTabOutputActive(sw) || (hasNotif && m_tabActivityHighlightEnabled)));
    sw->setProperty("tabOutputActivityVisual", showOutputActivity);

    if(connState == QWoShowerWidget::eTabStateDisconnected) {
        m_tab->setTabTextColor(idx, QColor(QStringLiteral("#EE534F")));
    }else if(connState == QWoShowerWidget::eTabStatePartialDisconnected) {
        m_tab->setTabTextColor(idx, QColor(QStringLiteral("#F0883E")));
    }else if(showOutputActivity || hasNotif) {
        const bool isLightSkin = (QWoTheme::instance()->skinUniqueName() == QLatin1String("light"));
        const TabActivityPalette pal = resolveTabActivityPalette(m_tabActivityStyle, isLightSkin);
        m_tab->setTabTextColor(idx, pal.text);
    }else{
        m_tab->setTabTextColor(idx, QColor());
    }
    m_tab->update();
}

bool QWoMainWindow::isTabNotified(QWoShowerWidget *tabOwner) const
{
    return tabOwner != nullptr && m_notifiedTabs.contains(tabOwner);
}

void QWoMainWindow::handleTerminalNotification(QWoShowerWidget *tabOwner, const QString &title, const QString &body)
{
    int tabIdx = -1;
    if(m_tab && tabOwner) {
        for(int i = 0; i < m_tab->count(); ++i) {
            if(m_tab->tabData(i).value<QWoShowerWidget*>() == tabOwner) {
                tabIdx = i;
                break;
            }
        }
    }

    const QString badgePrefix = QString(QChar(0x25CF)) + QLatin1Char(' ');
    QString tabLabel;
    if(tabIdx >= 0 && m_tab) {
        tabLabel = m_tab->tabText(tabIdx);
        if(tabLabel.startsWith(badgePrefix)) {
            tabLabel = tabLabel.mid(badgePrefix.length());
        }
    }

    const bool isBackgroundTab = (tabIdx >= 0 && m_tab && tabIdx != m_tab->currentIndex());
    const bool isWindowUnfocused = !isActiveWindow();

    if(isBackgroundTab && tabOwner && m_tab) {
        if(!m_notifiedTabs.contains(tabOwner)) {
            QMetaObject::Connection conn = QObject::connect(tabOwner, &QObject::destroyed, this, [this](QObject *obj) {
                m_notifiedTabs.remove(obj);
            });
            m_notifiedTabs.insert(tabOwner, conn);
        }
        QString curText = m_tab->tabText(tabIdx);
        if(!curText.startsWith(badgePrefix)) {
            m_tab->setTabText(tabIdx, badgePrefix + curText);
        }
        refreshTabVisualState(tabIdx);
    }

    const QString notifTitle = !title.isEmpty() ? title : (!tabLabel.isEmpty() ? tabLabel : tr("FOSTerm"));
    const QString notifBody = !body.isEmpty() ? body : notifTitle;
    if(notifBody != notifTitle) {
        showTemporaryStatus(badgePrefix + notifTitle + QLatin1String(": ") + notifBody, 5000);
    }else{
        showTemporaryStatus(badgePrefix + notifTitle, 5000);
    }

    if(isBackgroundTab || isWindowUnfocused) {
        const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
        if(nowMs - m_lastTrayNotifyMs >= 3000) {
            m_lastTrayNotifyMs = nowMs;
            QApplication::alert(this, 0);
        }
    }
}

void QWoMainWindow::onSwitchToNextTab()
{
    if(m_tab == nullptr || m_tab->count() <= 1) {
        return;
    }
    int next = (m_tab->currentIndex() + 1) % m_tab->count();
    m_tab->setCurrentIndex(next);
    focusActiveTabContent();
}

void QWoMainWindow::onSwitchToPrevTab()
{
    if(m_tab == nullptr || m_tab->count() <= 1) {
        return;
    }
    int count = m_tab->count();
    int prev = (m_tab->currentIndex() - 1 + count) % count;
    m_tab->setCurrentIndex(prev);
    focusActiveTabContent();
}

void QWoMainWindow::onSwitchToTabIndex(int index)
{
    if(m_tab == nullptr || m_tab->count() == 0) {
        return;
    }
    int count = m_tab->count();
    int target = (index < 0) ? (count - 1) : index;
    if(target >= 0 && target < count) {
        m_tab->setCurrentIndex(target);
        focusActiveTabContent();
    }
}

void QWoMainWindow::focusActiveTabContent()
{
    QWoShowerWidget *w = activeShowerWidget();
    if(w == nullptr) {
        return;
    }
    const QList<QWoPasswordInput*> pwds = w->findChildren<QWoPasswordInput*>();
    for(QWoPasswordInput *pwd : pwds) {
        if(pwd != nullptr && pwd->isVisible()) {
            if(QLineEdit *edit = pwd->findChild<QLineEdit*>()) {
                edit->setFocus(Qt::OtherFocusReason);
            }else{
                pwd->setFocus(Qt::OtherFocusReason);
            }
            return;
        }
    }
    if(QWoTermWidgetImpl *impl = qobject_cast<QWoTermWidgetImpl*>(w)) {
        QList<QPointer<QWoTermWidget>> terms = impl->termAll();
        QWoTermWidget *tabLast = qobject_cast<QWoTermWidget*>(impl->lastFocusWidget());
        if(tabLast != nullptr && terms.contains(tabLast) && tabLast->isVisible()) {
            if(QKxTermItem *item = tabLast->termItem()) {
                item->setFocus(Qt::OtherFocusReason);
                return;
            }
            tabLast->setFocus(Qt::OtherFocusReason);
            return;
        }
        QWoTermWidget *globalLast = QWoTermWidget::lastFocusTermWidget();
        for(int i = 0; i < terms.size(); ++i) {
            QWoTermWidget *tw = terms.at(i);
            if(tw != nullptr && tw == globalLast && tw->isVisible()) {
                if(QKxTermItem *item = tw->termItem()) {
                    item->setFocus(Qt::OtherFocusReason);
                    return;
                }
                tw->setFocus(Qt::OtherFocusReason);
                return;
            }
        }
        for(int i = 0; i < terms.size(); ++i) {
            QWoTermWidget *tw = terms.at(i);
            if(tw != nullptr && tw->isVisible()) {
                if(QKxTermItem *item = tw->termItem()) {
                    item->setFocus(Qt::OtherFocusReason);
                    return;
                }
                tw->setFocus(Qt::OtherFocusReason);
                return;
            }
        }
    }
    w->setFocus(Qt::OtherFocusReason);
}

void QWoMainWindow::onDuplicateCurrentTab()
{
    if(m_shower) {
        m_shower->duplicateCurrentTab();
    }
}

void QWoMainWindow::onSessionOptions()
{
    QWoShowerWidget *w = activeShowerWidget();
    if(QWoTermWidgetImpl *impl = qobject_cast<QWoTermWidgetImpl*>(w)) {
        QWoTermWidget *tw = qobject_cast<QWoTermWidget*>(impl->lastFocusWidget());
        if(tw == nullptr) {
            QList<QPointer<QWoTermWidget>> terms = impl->termAll();
            for(int i = 0; i < terms.size(); ++i) {
                if(terms.at(i) != nullptr) {
                    tw = terms.at(i);
                    break;
                }
            }
        }
        if(tw != nullptr) {
            tw->openSessionOptions();
            updateStatusBarInfo();
            focusActiveTabContent();
            return;
        }
    }
    // Fallback: open Default Session Options (global TTY defaults)
    QWoSessionTTYProperty dlg(QWoSessionTTYProperty::ETTY_Default, this);
    dlg.setSessionTitle(tr("Default Session"));
    int code = dlg.exec();
    if(code == QDialog::Accepted || code == QDialog::Accepted + 1) {
        QList<QPointer<QWoTermWidget>> all = QWoTermWidget::termsAll();
        for(int i = 0; i < all.size(); ++i) {
            if(all.at(i) != nullptr) {
                all.at(i)->reloadProperty();
            }
        }
        updateStatusBarInfo();
    }
    focusActiveTabContent();
}

void QWoMainWindow::onChooseTerminalFont()
{
    QWoTermWidget *tw = activeTermWidget();
    if(tw == nullptr) {
        return;
    }
    QFont cur = tw->currentTerminalFont();
    bool ok = false;
    QFont chosen = QFontDialog::getFont(&ok, cur, this, tr("Select Terminal Font"));
    if(ok) {
        int pt = chosen.pointSize() > 0 ? chosen.pointSize() : cur.pointSize();
        tw->applySessionFont(chosen.family(), pt, true);
        updateStatusBarInfo();
    }
    focusActiveTabContent();
}

static bool isCommandInputTerminalReady(QWoTermWidget *t);

static QByteArray encodeQuickPayloadForTerminal(const QByteArray &payload, const QString &codecName)
{
    if(payload.isEmpty()) {
        return payload;
    }
    const QString norm = codecName.trimmed().toUpper();
    if(norm.isEmpty() || norm == QLatin1String("UTF-8") || norm == QLatin1String("UTF8")) {
        return payload;
    }
    QTextCodec *utf8 = QTextCodec::codecForName("UTF-8");
    if(!utf8) {
        return payload;
    }
    QTextCodec::ConverterState state;
    const QString decoded = utf8->toUnicode(payload.constData(), payload.size(), &state);
    if(state.invalidChars > 0 || state.remainingChars > 0) {
        // Contains raw non-UTF-8 escape bytes (e.g. \xFF): pass through verbatim.
        return payload;
    }
    return QWoCommandInputWidget::encodeForCodec(decoded, codecName);
}

void QWoMainWindow::onSendQuickCommand(const QByteArray &payload, bool sendToAllPanes)
{
    if(payload.isEmpty()) {
        return;
    }
    QWoShowerWidget *w = activeShowerWidget();
    if(w == nullptr) {
        return;
    }
    auto sendToReadyTerm = [&](QWoTermWidget *t) -> bool {
        if(!isCommandInputTerminalReady(t)) {
            return false;
        }
        const QByteArray encoded = encodeQuickPayloadForTerminal(payload, t->currentTextCodec());
        if(encoded.isEmpty()) {
            return false;
        }
        t->sendInput(encoded);
        return true;
    };
    QWoTermWidgetImpl *impl = qobject_cast<QWoTermWidgetImpl*>(w);
    if(impl != nullptr) {
        QList<QPointer<QWoTermWidget>> terms = impl->termAll();
        if(terms.isEmpty()) {
            return;
        }
        if(sendToAllPanes) {
            QWoTermWidget *focusTarget = nullptr;
            for(int i = 0; i < terms.size(); ++i) {
                QWoTermWidget *t = terms.at(i);
                if(sendToReadyTerm(t) && focusTarget == nullptr) {
                    focusTarget = t;
                }
            }
            if(focusTarget) {
                focusTarget->setFocus();
            }
        }else{
            QWoTermWidget *target = WoCommandDispatch::resolveSinglePaneTarget(
                terms,
                qobject_cast<QWoTermWidget*>(impl->lastFocusWidget()),
                QWoTermWidget::lastFocusTermWidget());
            if(target != nullptr) {
                if(sendToReadyTerm(target)) {
                    target->setFocus();
                }
            }else{
                showTemporaryStatus(tr("Cannot determine active pane in current tab; click a terminal pane first."), 2500);
            }
        }
        return;
    }
    QWoTermWidget *tw = w->findChild<QWoTermWidget*>();
    if(sendToReadyTerm(tw)) {
        tw->setFocus();
    }
}

void QWoMainWindow::onSendQuickCommandSequence(const QString &label, const QList<QuickCommandStep> &steps, bool sendToAllPanes)
{
    if(steps.isEmpty()) {
        return;
    }
    QWoShowerWidget *w = activeShowerWidget();
    if(w == nullptr) {
        return;
    }

    // Snapshot ready target terminal(s) and their connection generations at trigger time
    // so switching tabs or reconnecting mid-delay never sends to the wrong host/session.
    QList<QPointer<QWoTermWidget>> rawTargets;
    QWoTermWidgetImpl *impl = qobject_cast<QWoTermWidgetImpl*>(w);
    if(impl != nullptr) {
        QList<QPointer<QWoTermWidget>> terms = impl->termAll();
        if(terms.isEmpty()) {
            return;
        }
        if(sendToAllPanes) {
            rawTargets = terms;
        }else{
            QWoTermWidget *target = WoCommandDispatch::resolveSinglePaneTarget(
                terms,
                qobject_cast<QWoTermWidget*>(impl->lastFocusWidget()),
                QWoTermWidget::lastFocusTermWidget());
            if(target != nullptr) {
                rawTargets.append(target);
            }else{
                showTemporaryStatus(tr("Cannot determine active pane in current tab; click a terminal pane first."), 2500);
                return;
            }
        }
    }else{
        QWoTermWidget *tw = w->findChild<QWoTermWidget*>();
        if(tw != nullptr) {
            rawTargets.append(tw);
        }
    }

    QList<WoCommandDispatch::LockedTarget<QPointer<QWoTermWidget>>> targets;
    for(int i = 0; i < rawTargets.size(); ++i) {
        QWoTermWidget *t = rawTargets.at(i).data();
        if(isCommandInputTerminalReady(t)) {
            WoCommandDispatch::LockedTarget<QPointer<QWoTermWidget>> lt;
            lt.target = rawTargets.at(i);
            lt.generation = t->connectionGeneration();
            targets.append(lt);
        }
    }
    if(targets.isEmpty()) {
        return;
    }

    QuickSeqTask task;
    task.token = ++m_quickSeqToken;
    task.label = label;
    task.steps = steps;
    task.index = 0;
    task.currentWaitMs = 0;
    task.owner = w;
    task.targets = targets;
    m_activeQuickSeqs.insert(task.token, task);

    const quint64 taskToken = task.token;
    QObject::connect(w, &QObject::destroyed, this, [this, taskToken]() {
        if(m_activeQuickSeqs.remove(taskToken) > 0) {
            refreshQuickSeqStatusUi();
        }
    });

    refreshQuickSeqStatusUi();
    onRunNextQuickCommandStep(task.token);
}

void QWoMainWindow::onRunNextQuickCommandStep(quint64 token)
{
    if(!m_activeQuickSeqs.contains(token)) {
        return;
    }
    QuickSeqTask &task = m_activeQuickSeqs[token];
    if(task.index >= task.steps.size() || task.owner.isNull()) {
        m_activeQuickSeqs.remove(token);
        refreshQuickSeqStatusUi();
        return;
    }

    bool anyReady = false;
    for(int t = 0; t < task.targets.size(); ++t) {
        QWoTermWidget *tw = task.targets.at(t).target.data();
        if(isCommandInputTerminalReady(tw) && tw->connectionGeneration() == task.targets.at(t).generation) {
            anyReady = true;
            break;
        }
    }
    if(!anyReady) {
        m_activeQuickSeqs.remove(token);
        refreshQuickSeqStatusUi();
        return;
    }

    const QuickCommandStep step = task.steps.at(task.index);
    task.currentWaitMs = step.delayMs;

    auto dispatchStep = [=]() {
        if(!m_activeQuickSeqs.contains(token)) {
            return;
        }
        QuickSeqTask &cur = m_activeQuickSeqs[token];
        if(cur.owner.isNull()) {
            m_activeQuickSeqs.remove(token);
            refreshQuickSeqStatusUi();
            return;
        }
        QWoTermWidget *focusTarget = nullptr;
        int sentCount = 0;
        int skippedCount = 0;
        WoCommandDispatch::dispatchLockedSequenceChunk(
            cur.targets,
            [](const QPointer<QWoTermWidget> &p) { return isCommandInputTerminalReady(p.data()); },
            [](const QPointer<QWoTermWidget> &p) { return p ? p->connectionGeneration() : 0; },
            [&](const QPointer<QWoTermWidget> &p) -> bool {
                QWoTermWidget *tw = p.data();
                if(tw == nullptr) {
                    return false;
                }
                if(!step.payload.isEmpty()) {
                    const QByteArray encoded = encodeQuickPayloadForTerminal(step.payload, tw->currentTextCodec());
                    if(!encoded.isEmpty()) {
                        tw->sendInput(encoded);
                    }
                }
                if(focusTarget == nullptr) {
                    focusTarget = tw;
                }
                return true;
            },
            &sentCount,
            &skippedCount);
        if(focusTarget != nullptr && activeShowerWidget() == cur.owner) {
            focusTarget->setFocus();
        }
        cur.index++;
        cur.currentWaitMs = 0;
        onRunNextQuickCommandStep(token);
    };

    if(step.delayMs > 0) {
        refreshQuickSeqStatusUi();
        QTimer::singleShot(step.delayMs, this, dispatchStep);
    }else{
        dispatchStep();
    }
}

void QWoMainWindow::onCancelQuickCommandSequence()
{
    m_activeQuickSeqs.clear();
    refreshQuickSeqStatusUi();
}

void QWoMainWindow::refreshQuickSeqStatusUi()
{
    int count = m_activeQuickSeqs.size();
    if(m_btnStopQuickSeq) {
        m_btnStopQuickSeq->setVisible(count > 0);
        m_btnStopQuickSeq->setText(count > 1 ? tr("Stop Delay (%1)").arg(count) : tr("Stop Delay"));
    }
    if(count == 0) {
        updateStatusBarInfo();
        return;
    }
    if(m_lblStatusTab) {
        const QuickSeqTask &latest = m_activeQuickSeqs.last();
        double sec = latest.currentWaitMs / 1000.0;
        if(count == 1) {
            m_lblStatusTab->setText(
                QStringLiteral("  ") + tr("Quick \"%1\" [%2/%3] — waiting %4s...")
                .arg(latest.label).arg(latest.index + 1).arg(latest.steps.size()).arg(QString::number(sec, 'f', 1)));
        }else{
            m_lblStatusTab->setText(
                QStringLiteral("  ") + tr("Running %1 delayed commands (latest: \"%2\" [%3/%4], waiting %5s...)")
                .arg(count).arg(latest.label).arg(latest.index + 1).arg(latest.steps.size()).arg(QString::number(sec, 'f', 1)));
        }
    }
}

void QWoMainWindow::onToggleQuickCommandBar(bool visible)
{
    if(m_quickCmdBar) {
        m_quickCmdBar->setVisible(visible);
    }
    QWoSetting::setValue("quickCommandBar/visible", visible);
    if(m_btnStatusQuickCmds) {
        m_btnStatusQuickCmds->blockSignals(true);
        m_btnStatusQuickCmds->setChecked(visible);
        m_btnStatusQuickCmds->blockSignals(false);
    }
    if(m_actQuickCmdBar) {
        m_actQuickCmdBar->blockSignals(true);
        m_actQuickCmdBar->setChecked(visible);
        m_actQuickCmdBar->blockSignals(false);
    }
}

void QWoMainWindow::onToggleCommandInput(bool visible)
{
    if(m_cmdInputWidget) {
        if(!visible && m_cmdInputWidget->isVisible()) {
            int h = m_cmdInputWidget->height();
            if(h >= 68) {
                QWoSetting::setValue("commandInput/height", h);
            }
        }
        m_cmdInputWidget->setVisible(visible);
        if(visible && m_centralSplitter) {
            int savedH = QWoSetting::value("commandInput/height", 96).toInt();
            savedH = qBound(68, savedH, 360);
            int totalH = m_centralSplitter->height();
            if(totalH > savedH + 120) {
                m_centralSplitter->setSizes(QList<int>() << (totalH - savedH) << savedH);
            }
            m_cmdInputWidget->focusEditor();
        }else if(!visible) {
            focusActiveTabContent();
        }
    }
    QWoSetting::setValue("commandInput/visible", visible);
    if(m_btnStatusCmdInput) {
        m_btnStatusCmdInput->blockSignals(true);
        m_btnStatusCmdInput->setChecked(visible);
        m_btnStatusCmdInput->blockSignals(false);
    }
    if(m_actCmdInput) {
        m_actCmdInput->blockSignals(true);
        m_actCmdInput->setChecked(visible);
        m_actCmdInput->blockSignals(false);
    }
}

void QWoMainWindow::onSendCommandInput(const QString &text, int targetMode, int *outSentCount)
{
    dispatchCommandInput(text, QByteArray(), false, targetMode, outSentCount);
}

void QWoMainWindow::onSendCommandRawBytes(const QByteArray &rawBytes, int targetMode, int *outSentCount)
{
    dispatchCommandInput(QString(), rawBytes, true, targetMode, outSentCount);
}

void QWoMainWindow::onSaveCommandInputAsQuickCommand(const QString &command, bool appendEnter, bool parseEscapes)
{
    if(m_quickCmdBar) {
        if(!m_quickCmdBar->isVisible()) {
            onToggleQuickCommandBar(true);
        }
        m_quickCmdBar->openAddDialogWithPreset(command, appendEnter, parseEscapes);
    }
}

QList<QPointer<QWoTermWidget>> QWoMainWindow::collectCommandInputTargets(int targetMode, bool *outAmbiguous)
{
    QList<QPointer<QWoTermWidget>> targets;
    if(outAmbiguous) {
        *outAmbiguous = false;
    }

    auto collectFromWidget = [&](QWidget *w, bool allPanes) {
        if(w == nullptr) {
            return;
        }
        if(QWoTermWidgetImpl *impl = qobject_cast<QWoTermWidgetImpl*>(w)) {
            QList<QPointer<QWoTermWidget>> terms = impl->termAll();
            if(terms.isEmpty()) {
                return;
            }
            if(allPanes) {
                for(int i = 0; i < terms.size(); ++i) {
                    if(terms.at(i)) {
                        targets.append(terms.at(i));
                    }
                }
            }else{
                QWoTermWidget *target = WoCommandDispatch::resolveSinglePaneTarget(
                    terms,
                    qobject_cast<QWoTermWidget*>(impl->lastFocusWidget()),
                    QWoTermWidget::lastFocusTermWidget());
                if(target != nullptr) {
                    targets.append(QPointer<QWoTermWidget>(target));
                }else if(outAmbiguous) {
                    *outAmbiguous = true;
                }
            }
            return;
        }
        if(QWoTermWidget *tw = w->findChild<QWoTermWidget*>()) {
            targets.append(QPointer<QWoTermWidget>(tw));
        }
    };

    if(targetMode == static_cast<int>(QWoCommandInputWidget::TargetAllTabs)) {
        if(m_shower) {
            for(int i = 0; i < m_shower->count(); ++i) {
                collectFromWidget(m_shower->widget(i), true);
            }
        }
        return targets;
    }
    const bool allPanes = (targetMode == static_cast<int>(QWoCommandInputWidget::TargetCurrentTabPanes));
    collectFromWidget(activeShowerWidget(), allPanes);
    return targets;
}

static bool isCommandInputTerminalReady(QWoTermWidget *t)
{
    if(t == nullptr) {
        return false;
    }
    const QWoTermWidget::EConnectionState st = t->connectionState();
    // Skip disconnected / connecting terminals so we never count dropped writes or trigger reconnect popups.
    if(st == QWoTermWidget::ECS_Disconnected || st == QWoTermWidget::ECS_Connecting) {
        return false;
    }
    if(t->termItem() && t->termItem()->readOnly()) {
        return false;
    }
    return true;
}

void QWoMainWindow::onLockCommandInputTargets(int targetMode, int *outCount)
{
    bool ambiguous = false;
    const QList<QPointer<QWoTermWidget>> candidates = collectCommandInputTargets(targetMode, &ambiguous);
    // Lock ONLY targets that are ready at the start of a multi-line or timed sequence, along
    // with their connectionGeneration, so unready terminals cannot join mid-sequence and a
    // rapidly disconnected+reconnected terminal is permanently excluded from remaining lines.
    m_cmdInputLockedTargets = WoCommandDispatch::filterReadyTargetsForLock(
        candidates,
        [](const QPointer<QWoTermWidget> &p) { return isCommandInputTerminalReady(p.data()); },
        [](const QPointer<QWoTermWidget> &p) { return p ? p->connectionGeneration() : 0; });
    m_cmdInputTargetsLocked = !m_cmdInputLockedTargets.isEmpty();
    if(outCount) {
        *outCount = m_cmdInputLockedTargets.size();
    }
    if(!m_cmdInputTargetsLocked) {
        m_cmdInputLockedTargets.clear();
    }
}

void QWoMainWindow::onUnlockCommandInputTargets()
{
    m_cmdInputTargetsLocked = false;
    m_cmdInputLockedTargets.clear();
}

void QWoMainWindow::dispatchCommandInput(const QString &text, const QByteArray &rawBytes, bool isRawBytes, int targetMode, int *outSentCount)
{
    if(outSentCount) {
        *outSentCount = 0;
    }
    if(isRawBytes ? rawBytes.isEmpty() : text.isEmpty()) {
        return;
    }

    int sentCount = 0;
    int skippedCount = 0;
    bool ambiguousPane = false;

    const bool recordHist = !isRawBytes && QWoSetting::termAutoCompleteEnabled();
    const QStringList historyLines = recordHist
        ? WoCommandHistoryUtil::extractHistoryLinesFromDispatch(text)
        : QStringList();

    auto sendToTarget = [&](const QPointer<QWoTermWidget> &tp) -> bool {
        QWoTermWidget *t = tp.data();
        if(t == nullptr) {
            return false;
        }
        const QByteArray encoded = isRawBytes
            ? rawBytes
            : QWoCommandInputWidget::encodeForCodec(text, t->currentTextCodec());
        if(encoded.isEmpty()) {
            return false;
        }
        t->sendInput(encoded);
        for(int h = 0; h < historyLines.size(); ++h) {
            QWoCommandHistory::instance()->recordCommand(historyLines.at(h), t->target());
        }
        return true;
    };

    // Timed / line-by-line runs use the ready targets + connection generations captured at start,
    // and permanently evict any target that disconnects, reconnects, or fails mid-sequence.
    if(m_cmdInputTargetsLocked) {
        WoCommandDispatch::dispatchLockedSequenceChunk(
            m_cmdInputLockedTargets,
            [](const QPointer<QWoTermWidget> &p) { return isCommandInputTerminalReady(p.data()); },
            [](const QPointer<QWoTermWidget> &p) { return p ? p->connectionGeneration() : 0; },
            sendToTarget,
            &sentCount,
            &skippedCount);
    }else{
        const QList<QPointer<QWoTermWidget>> targets = collectCommandInputTargets(targetMode, &ambiguousPane);
        for(int i = 0; i < targets.size(); ++i) {
            const QPointer<QWoTermWidget> &tp = targets.at(i);
            if(!isCommandInputTerminalReady(tp.data()) || !sendToTarget(tp)) {
                ++skippedCount;
                continue;
            }
            ++sentCount;
        }
    }

    if(outSentCount) {
        *outSentCount = sentCount;
    }

    if(targetMode == static_cast<int>(QWoCommandInputWidget::TargetAllTabs)) {
        if(sentCount > 0 && skippedCount > 0) {
            showTemporaryStatus(
                tr("Broadcast command to %1 terminal(s) (%2 disconnected/skipped)").arg(sentCount).arg(skippedCount),
                2600);
        }else if(sentCount > 0) {
            showTemporaryStatus(tr("Broadcast command to %1 terminal(s)").arg(sentCount), 2200);
        }else if(skippedCount > 0) {
            showTemporaryStatus(
                tr("No connected terminal to receive command (%1 disconnected/skipped)").arg(skippedCount),
                2600);
        }else{
            showTemporaryStatus(tr("No open terminal to receive command"), 2200);
        }
        return;
    }

    const bool allPanes = (targetMode == static_cast<int>(QWoCommandInputWidget::TargetCurrentTabPanes));
    if(ambiguousPane) {
        showTemporaryStatus(tr("Cannot determine active pane in current tab; click a terminal pane first."), 2600);
    }else if(sentCount == 0 && skippedCount > 0) {
        if(allPanes) {
            showTemporaryStatus(
                tr("No connected pane in current tab (%1 disconnected/skipped)").arg(skippedCount),
                2600);
        }else{
            showTemporaryStatus(tr("Current terminal is not connected; command was not sent"), 2600);
        }
    }else if(sentCount == 0) {
        showTemporaryStatus(tr("No active terminal to receive command"), 2200);
    }else if(allPanes && skippedCount > 0) {
        showTemporaryStatus(
            tr("Sent command to %1 pane(s) (%2 disconnected/skipped)").arg(sentCount).arg(skippedCount),
            2600);
    }else if(allPanes && sentCount > 1) {
        showTemporaryStatus(tr("Sent command to %1 panes in current tab").arg(sentCount), 2200);
    }
}

void QWoMainWindow::onPlaybookButtonClicked()
{
    QWoPlaybookManageDialog dlg(this);
    if(dlg.exec() == QDialog::Accepted+1) {
        m_shower->openPlayBook(dlg.name(), dlg.path());
    }
}

void QWoMainWindow::onPlaybookAssistButtonClicked(QToolButton* btn)
{
    QRect rt = btn->rect();
    QPoint pt = btn->mapToGlobal(rt.bottomLeft());
    QMenu menu(this);
    menu.addAction(QIcon("../private/skins/black/nodes.png"), tr("Open remote session"), this, SLOT(onOpenRemoteSession()));
    menu.addAction(QIcon("../private/skins/black/console.png"), tr("Open local session"), this, SLOT(onOpenLocalSession()));
    menu.addAction(QIcon("../private/skins/black/serialport.png"), tr("Open serialport session"), this, SLOT(onOpenSerialPort()));
    menu.exec(pt);
}

void QWoMainWindow::onTunnelButtonClicked()
{
    if(QWoSetting::tunnelRunAsDaemon() && QKxVer::instance()->isFullFeather()) {
        if(m_dlgTunnel) {
            m_dlgTunnel->deleteLater();
        }
        QWoTunnelFactory::instance()->releaseAll();
        QString pathApp = QCoreApplication::applicationFilePath();
        QString cmd = QString("\"%1\" --tunnel").arg(pathApp);
        QProcess::startDetached(cmd);
    }else{
        if(m_dlgTunnel == nullptr) {
            m_dlgTunnel = new QWoTunnelDialog(this);
        }
        m_dlgTunnel->exec();
    }
}

void QWoMainWindow::onTunnelAssistButtonClicked(QToolButton *btn)
{

}

void QWoMainWindow::onActionNewTriggered()
{
    onNewSession();
}

void QWoMainWindow::onActionQuickConnectTriggered()
{
    onQuickConnect();
}

void QWoMainWindow::onActionSessionManagerTabTriggered()
{
    onOpenSessionManagerTab();
}

void QWoMainWindow::onActionOpenRemoteTriggered()
{
    onOpenRemoteSession();
}

void QWoMainWindow::onActionOpenLocalTriggered()
{
    onOpenLocalSession();
}

void QWoMainWindow::onActionOpenSerialportTriggered()
{
    onOpenSerialPort();
}

void QWoMainWindow::onActionBackupTriggered()
{
    if(QKxVer::instance()->isFullFeather()) {
        QWoDbPowerBackupDialog dlg(this);
        dlg.exec();
    }else{
        QWoDbBackupDialog dlg(this);
        dlg.exec();
    }
}

void QWoMainWindow::onActionRestoreTriggered()
{
    if(QKxVer::instance()->isFullFeather()) {
        QWoDBPowerRestoreDialog dlg(this);
        dlg.exec();
    }else{
        QWoDBRestoreDialog dlg(this);
        dlg.exec();
    }
}

void QWoMainWindow::onActionMigrateTriggered()
{
    QWoDBMigrateDialog dlg(this);
    dlg.exec();
}

void QWoMainWindow::onActionExitTriggered()
{
    close();
}

void QWoMainWindow::onActionToolbarTriggered()
{
    if(ui->mainToolBar == nullptr) {
        return;
    }
    bool show = !ui->mainToolBar->isVisible();
    ui->mainToolBar->setVisible(show);
    QWoSetting::setValue("toolbar/visible", show);
    if(ui->actionToolBar) {
        ui->actionToolBar->setChecked(show);
    }
}

void QWoMainWindow::onActionStatusBarTriggered()
{
    if(ui->statusBar == nullptr) {
        return;
    }
    bool show = !ui->statusBar->isVisible();
    ui->statusBar->setVisible(show);
    QWoSetting::setValue("statusBar/visible", show);
    if(m_actStatusBar) {
        m_actStatusBar->setChecked(show);
    }
}

void QWoMainWindow::onActionSessionListTriggered()
{
    onLayout();
    if(ui->actionSessionList && m_sessionDock) {
        ui->actionSessionList->setChecked(m_sessionDock->isVisible());
    }
}

void QWoMainWindow::onActionTTYOptionsTriggered()
{
    QWoSessionTTYProperty dlg(QWoSessionTTYProperty::ETTY_Default, this);
    dlg.exec();
}

void QWoMainWindow::onActionVNCOptionsTriggered()
{
    QWoSessionVNCProperty dlg(this);
    dlg.exec();
}

void QWoMainWindow::onActionRDPOptionsTriggered()
{
    QWoSessionRDPProperty dlg(this);
    dlg.exec();
}

void QWoMainWindow::onActionFtpOptionsTriggered()
{
    QWoSessionFtpProperty dlg(false, this);
    dlg.exec();
}

void QWoMainWindow::onActionSystemOptionsTriggered()
{
    QWoSystemOptionDialog dlg(this);
    if(dlg.exec() == QDialog::Accepted) {
        // Apply mouse, copy/paste, output highlighting, UI font size, quick command bar, and custom shortcut changes immediately
        QWoApplication::applyDefaultUiFont(true);
        applyGlobalInputPreferences();
        applyCustomShortcuts();
        reloadQuickCommandBar(false);
        if(auto *mainTab = dynamic_cast<QWoMainTabBar*>(m_tab.data())) {
            mainTab->scheduleLayoutRefresh();
        }
        if(m_quickCmdBar != nullptr) {
            m_quickCmdBar->refreshDisplayMetrics();
        }
        if(ui->menuBar != nullptr) {
            ui->menuBar->updateGeometry();
            ui->menuBar->adjustSize();
        }

        QString lang = dlg.language();
        QString skin = dlg.skin();
        QString langNow = QWoSetting::languageFileName();
        QString skinNow = QWoTheme::instance()->skinUniqueName();
        bool langChanged = !lang.isEmpty() && lang != langNow;
        bool skinChanged = !skin.isEmpty() && skin != skinNow;
        if(langChanged || skinChanged) {
            if(langChanged) {
                QWoSetting::setLanguageFileName(lang);
            }
            if(skinChanged) {
                QWoTheme::instance()->setSkinUniqueName(skin);
            }
            if(QKxMessageBox::warning(this, tr("Configure information"), tr("The configure has been changed, restart application to take effect right now."), QMessageBox::Yes|QMessageBox::No) == QMessageBox::Yes) {
                saveLastState();
                QString path = QCoreApplication::instance()->applicationFilePath();
                if(QKxProcessLaunch::startDetached(path)) {
                    QMetaObject::invokeMethod(QCoreApplication::instance(), "quit", Qt::QueuedConnection);
                }
            }
        }
    }
}

void QWoMainWindow::onActionRestartOptionsTriggered()
{
    saveLastState();
    QString path = QCoreApplication::instance()->applicationFilePath();
    if(QKxProcessLaunch::startDetached(path)) {
        QMetaObject::invokeMethod(QCoreApplication::instance(), "quit", Qt::QueuedConnection);
    }
}

void QWoMainWindow::onActionSettingTriggered()
{
    QWoSettingDialog dlg(this);
    dlg.exec();
}

void QWoMainWindow::onActionCheckUpdateTriggered()
{
    if(!m_updateChecker) {
        m_updateChecker = new QWoUpdateChecker(this);
        QObject::connect(m_updateChecker, SIGNAL(updateAvailable(QWoUpdatePolicy::UpdateManifest)),
                         this, SLOT(onUpdateAvailable(QWoUpdatePolicy::UpdateManifest)));
        QObject::connect(m_updateChecker, SIGNAL(alreadyLatest(QString,QString)),
                         this, SLOT(onUpdateAlreadyLatest(QString,QString)));
        QObject::connect(m_updateChecker, SIGNAL(checkFailed(QString)),
                         this, SLOT(onUpdateCheckFailed(QString)));
    }
    m_updateCheckIsManual = true;
    if(ui->statusBar) {
        ui->statusBar->showMessage(tr("Checking for updates..."), 5000);
    }
    m_updateChecker->startCheck(QWoSetting::effectiveUpdateFeedUrl(), false);
}

void QWoMainWindow::onAutoCheckUpdate()
{
    if(!QWoSetting::autoCheckUpdateOnStartup()) {
        return;
    }
    if(m_updateChecker && m_updateChecker->isChecking()) {
        return;
    }
    if(!m_updateChecker) {
        m_updateChecker = new QWoUpdateChecker(this);
        QObject::connect(m_updateChecker, SIGNAL(updateAvailable(QWoUpdatePolicy::UpdateManifest)),
                         this, SLOT(onUpdateAvailable(QWoUpdatePolicy::UpdateManifest)));
        QObject::connect(m_updateChecker, SIGNAL(alreadyLatest(QString,QString)),
                         this, SLOT(onUpdateAlreadyLatest(QString,QString)));
        QObject::connect(m_updateChecker, SIGNAL(checkFailed(QString)),
                         this, SLOT(onUpdateCheckFailed(QString)));
    }
    m_updateCheckIsManual = false;
    m_updateChecker->startCheck(QWoSetting::effectiveUpdateFeedUrl(), true);
}

void QWoMainWindow::onUpdateBadgeClicked()
{
    if(!m_pendingUpdateManifest.isValid()) {
        onActionCheckUpdateTriggered();
        return;
    }
    bool skipped = false;
    bool recheck = false;
    QWoVersionUpgradeTipDialog::showManifest(m_pendingUpdateManifest, this, &skipped, &recheck);
    if(skipped) {
        refreshUpdateBadgeUi();
    }
    if(recheck) {
        onActionCheckUpdateTriggered();
    }
}

void QWoMainWindow::onUpdateAvailable(const QWoUpdatePolicy::UpdateManifest &manifest)
{
    m_pendingUpdateManifest = manifest;
    const bool manual = m_updateCheckIsManual;
    m_updateCheckIsManual = false;
    refreshUpdateBadgeUi();

    if(manual) {
        if(ui->statusBar) {
            ui->statusBar->clearMessage();
        }
        bool skipped = false;
        bool recheck = false;
        QWoVersionUpgradeTipDialog::showManifest(manifest, this, &skipped, &recheck);
        if(skipped) {
            refreshUpdateBadgeUi();
        }
        if(recheck) {
            onActionCheckUpdateTriggered();
        }
    }
}

void QWoMainWindow::onUpdateAlreadyLatest(const QString &currentVersion, const QString &remoteVersion)
{
    Q_UNUSED(remoteVersion)
    m_pendingUpdateManifest = QWoUpdatePolicy::UpdateManifest();
    const bool manual = m_updateCheckIsManual;
    m_updateCheckIsManual = false;
    refreshUpdateBadgeUi();

    if(manual) {
        if(ui->statusBar) {
            ui->statusBar->clearMessage();
        }
        QKxMessageBox::information(
            this,
            tr("Version Update"),
            tr("The current version (v%1) is already the latest version.").arg(currentVersion));
    }
}

void QWoMainWindow::onUpdateCheckFailed(const QString &errorMessage)
{
    const bool manual = m_updateCheckIsManual;
    m_updateCheckIsManual = false;
    if(!manual) {
        return;
    }
    if(ui->statusBar) {
        ui->statusBar->clearMessage();
    }
    const int ret = QKxMessageBox::warning(
        this,
        tr("Version Update"),
        tr("Failed to check for updates:\n%1\n\nWould you like to configure the update source URL?")
            .arg(errorMessage),
        QMessageBox::Yes | QMessageBox::No);
    if(ret == QMessageBox::Yes && QWoVersionUpgradeTipDialog::editUpdateSourceDialog(this)) {
        onActionCheckUpdateTriggered();
    }
}

void QWoMainWindow::onActionAboutTriggered()
{
    QWoAboutDialog dlg(this);
    dlg.exec();
}

void QWoMainWindow::onActionSshKeyManageTriggered()
{
    QWoIdentifyDialog::open(true, this);
}

void QWoMainWindow::onActionAdminTriggered()
{
    if(!QWoUtils::isUltimateVersion(this)) {
        return;
    }
    QString pass = QWoSetting::adminPassword();
    QInputDialog input(this);
    input.setWindowFlags(input.windowFlags() & ~Qt::WindowContextHelpButtonHint);
    input.setMinimumWidth(350);
    input.setWindowTitle(tr("Password input"));
    input.setLabelText(pass.isEmpty() ? tr("Login to the configuration of administrator for the first time, \r\nPlease input password to activate it.") : tr("Please input password to verify."));
    input.setTextEchoMode(QLineEdit::Password);
    input.adjustSize();
    int err = input.exec();
    if(err == 0) {
        return;
    }
    QString hitTxt = input.textValue();
    if(!pass.isEmpty()) {
        if(pass != hitTxt) {
            QKxMessageBox::information(this, tr("Password error"), tr("the password is not right."));
            return;
        }
    }else{
        QWoSetting::setAdminPassword(hitTxt.toUtf8());
    }
    QWoAdminDialog dlg(this);
    dlg.exec();
}

void QWoMainWindow::onActionPlaybookOptionsTriggered()
{
    QWoPlaybookManageDialog dlg(this);
    if(dlg.exec() == QDialog::Accepted+1) {
        m_shower->openPlayBook(dlg.name(), dlg.path());
    }
}

void QWoMainWindow::onFilterArrivedArrived(const QString &name, int type)
{
    onSessionReadyToConnect(name, type);
}

void QWoMainWindow::onFilterCreateArrived(const QString &name)
{
    QWoSessionProperty dlg(this);
    dlg.setName(name);
    if(name.contains(':')) {
        dlg.setHostPort(name);
    }
    QObject::connect(&dlg, SIGNAL(readyToConnect(QString, int)), this, SLOT(onSessionReadyToConnect(QString,int)));
    int retVal = dlg.exec();
    if(retVal == QWoSessionProperty::Save || retVal == QWoSessionProperty::Connect) {
        QWoHostListModel::instance()->refreshList();
    }
}

void QWoMainWindow::onFilterEditArrived(const QString &name)
{
    QWoSessionProperty dlg(this);
    dlg.setSession(name);
    QObject::connect(&dlg, SIGNAL(readyToConnect(QString, int)), this, SLOT(onSessionReadyToConnect(QString,int)));
    int retVal = dlg.exec();
    if(retVal == QWoSessionProperty::Save || retVal == QWoSessionProperty::Connect) {
        QWoHostListModel::instance()->refreshList();
    }
}

void QWoMainWindow::onFilterQuickConnectArrived(const QString &uri)
{
    HostInfo hi;
    int openType = EOT_SSH;
    if(!QWoQuickConnectWidget::parseQuickUri(uri, hi, openType)) {
        onQuickConnectWithUri(uri);
        return;
    }
    if(openType == EOT_PTY) {
        if(!hi.host.isEmpty()) {
            QString cmd, title;
            if(QWoQuickConnectWidget::resolveLocalShellShortcut(hi.host, cmd, title)) {
                onOpenLocalShellProfile(cmd, title);
                return;
            }
        }
        onOpenLocalSession();
        return;
    }
    if(openType == EOT_SERIALPORT) {
        onOpenSerialPort(hi.host);
        return;
    }
    // If enough info is present to connect directly (like WindTerm quick address bar), connect as temp session immediately
    bool needUser = (openType == EOT_SSH || openType == EOT_SFTP);
    if(!hi.host.isEmpty() && (!needUser || !hi.user.isEmpty())) {
        QVariantMap entry;
        entry.insert("openType", openType);
        entry.insert("protocol", QWoQuickConnectWidget::protocolLabel(openType));
        entry.insert("host", hi.host);
        entry.insert("port", hi.port);
        entry.insert("user", hi.user);
        QString disp = hi.user.isEmpty()
            ? QString("[%1] %2:%3").arg(QWoQuickConnectWidget::protocolLabel(openType), hi.host).arg(hi.port)
            : QString("[%1] %2@%3:%4").arg(QWoQuickConnectWidget::protocolLabel(openType), hi.user, hi.host).arg(hi.port);
        entry.insert("display", disp);
        QWoSetting::addQuickConnectHistory(entry);

        QString tempName = QWoSshConf::instance()->registerTempHost(hi);
        onSessionReadyToConnect(tempName, openType);
        return;
    }
    // Otherwise open Quick Connect dialog pre-populated so user can enter username/auth
    onQuickConnectWithUri(uri);
}

void QWoMainWindow::onActionStopSessionTriggered()
{
    QWoShowerWidget *shower = activeShowerWidget();
    if(shower == nullptr) {
        return;
    }

    shower->stopSession();
}

void QWoMainWindow::onActionReconnectSessionTriggered()
{
    QWoShowerWidget *shower = activeShowerWidget();
    if(shower == nullptr) {
        return;
    }

    shower->reconnectSession(false);
}

void QWoMainWindow::onActionReconnectAllSessionTriggered()
{
    QWoShowerWidget *shower = activeShowerWidget();
    if(shower == nullptr) {
        return;
    }

    shower->reconnectSession(true);
}

void QWoMainWindow::onActionLogToFileTriggered()
{
    QWoShowerWidget *shower = activeShowerWidget();
    if(shower == nullptr) {
        return;
    }
    shower->outputHistoryToFile();
}

void QWoMainWindow::onActionStopLogFileTriggered()
{
    QWoShowerWidget *shower = activeShowerWidget();
    if(shower == nullptr) {
        return;
    }
    shower->stopOutputHistoryToFile(false);
}

void QWoMainWindow::onActionStopAllLogFileTriggered()
{
    QWoShowerWidget *shower = activeShowerWidget();
    if(shower == nullptr) {
        return;
    }
    shower->stopOutputHistoryToFile(true);
}

void QWoMainWindow::onActionOpenLogFileTriggered()
{
    QString pathLast = QWoSetting::value("histroy/lastSavePath").toString();
    QDesktopServices::openUrl(QUrl::fromLocalFile(pathLast));
}

void QWoMainWindow::onActionOpenLogDirectoryTriggered()
{
    QString pathLast = QWoSetting::value("histroy/lastSavePath").toString();
    if(!pathLast.isEmpty()) {
        QFileInfo fi(pathLast);
        if(fi.isDir()) {
            QDesktopServices::openUrl(QUrl::fromLocalFile(pathLast));
        }else{
            QString path = fi.absolutePath();
            QDesktopServices::openUrl(QUrl::fromLocalFile(path));
        }
    }
}

void QWoMainWindow::onActionCopyTriggered()
{
    QWoTermWidget *term = activeTermWidget();
    if(term == nullptr) {
        return;
    }
    term->tryToCopy();
}

void QWoMainWindow::onActionPasteTriggered()
{
    QWoTermWidget *term = activeTermWidget();
    if(term == nullptr) {
        return;
    }
    term->tryToPaste();
}

void QWoMainWindow::onActionPasteSelectionTextTriggered()
{
    QWoTermWidget *term = activeTermWidget();
    if(term == nullptr) {
        return;
    }
    QString selTxt = term->selectedText();
    term->pastePlainText(selTxt);
}

void QWoMainWindow::onActionSelectAllTriggered()
{
    QWoTermWidget *term = activeTermWidget();
    if(term == nullptr) {
        return;
    }
    term->selectAllText();
}

void QWoMainWindow::onActionCopyAllTriggered()
{
    QWoTermWidget *term = activeTermWidget();
    if(term == nullptr) {
        return;
    }
    term->copyAllToClipboard();
}

void QWoMainWindow::onZoomIn()
{
    QWoTermWidget *term = activeTermWidget();
    if(term) {
        term->zoomIn();
    }
}

void QWoMainWindow::onZoomOut()
{
    QWoTermWidget *term = activeTermWidget();
    if(term) {
        term->zoomOut();
    }
}

void QWoMainWindow::onZoomReset()
{
    QWoTermWidget *term = activeTermWidget();
    if(term) {
        term->resetZoom();
    }
}

void QWoMainWindow::onToggleFullScreen()
{
    if(isFullScreen()) {
        showNormal();
    }else{
        showFullScreen();
    }
    if(m_actFullScreen) {
        m_actFullScreen->setChecked(isFullScreen());
    }
}

void QWoMainWindow::onToggleLogSession()
{
    QWoTermWidget *term = activeTermWidget();
    if(term == nullptr) {
        return;
    }
    if(term->hasHistoryFile()) {
        term->stopOutputHistoryFile();
    }else{
        term->outputHistoryToFile();
    }
}

void QWoMainWindow::onActionFindTriggered()
{
    QWoTermWidget *term = activeTermWidget();
    if(term == nullptr) {
        return;
    }
    term->setFindBarVisible(true);
}

void QWoMainWindow::onActionFindNextTriggered()
{
    QWoTermWidget *term = activeTermWidget();
    if(term == nullptr) {
        return;
    }
    term->findNext();
}

void QWoMainWindow::onActionFindPreviousTriggered()
{
    QWoTermWidget *term = activeTermWidget();
    if(term == nullptr) {
        return;
    }
    term->findPreview();
}

void QWoMainWindow::onActionFindAllTriggered()
{
    QWoTermWidget *term = activeTermWidget();
    if(term == nullptr) {
        return;
    }
    term->findAll();
}

void QWoMainWindow::onActionClearScreenTriggered()
{
    QWoTermWidget *term = activeTermWidget();
    if(term == nullptr) {
        return;
    }
    term->clearScreen();
}

void QWoMainWindow::onActionClearHistoryTriggered()
{
    QWoTermWidget *term = activeTermWidget();
    if(term == nullptr) {
        return;
    }
    term->clearHistory();
}

void QWoMainWindow::onActionClearAllTriggered()
{
    QWoTermWidget *term = activeTermWidget();
    if(term == nullptr) {
        return;
    }
    term->clearAll();
}

void QWoMainWindow::onActionResetWindowSizeTriggered()
{
    QWoTermWidget *term = activeTermWidget();
    if(term == nullptr) {
        return;
    }
    term->resetTermSize();
}

void QWoMainWindow::onActionTabCloseTriggered()
{
    int idx = m_tab->currentIndex();
    m_shower->closeTab(idx);
}

void QWoMainWindow::onActionLeftTabCloseTriggered()
{
    int idx = m_tab->currentIndex();
    m_shower->closeLeftTabs(idx);
}

void QWoMainWindow::onActionRightTabCloseTriggered()
{
    int idx = m_tab->currentIndex();
    m_shower->closeRightTabs(idx);
}

void QWoMainWindow::onActionOtherTabCloseTriggered()
{
    int idx = m_tab->currentIndex();
    m_shower->closeOtherTabs(idx);
}

void QWoMainWindow::onActionAllTabCloseTriggered()
{
    m_shower->closeAllTabs();
}

void QWoMainWindow::onActionTunnelTriggered()
{
    onTunnelButtonClicked();
}

void QWoMainWindow::onActionTopAlwayTriggered()
{
    Qt::WindowFlags flags = windowFlags();
    bool topAlway = flags.testFlag(Qt::WindowStaysOnTopHint);
    flags = flags.setFlag(Qt::BypassWindowManagerHint, !topAlway);
    flags = flags.setFlag(Qt::WindowStaysOnTopHint, !topAlway);
    setWindowFlags(flags);
    show();
}

void QWoMainWindow::onActionTrayModeTriggered()
{

}

void QWoMainWindow::onActionTranslucentTriggered()
{
    int level = QWoSetting::windownOpacity();
    bool turnOn = QWoSetting::windownOpacityEnable();
    QWoOpacitySettingDialog dlg(turnOn, level, this);
    QObject::connect(&dlg, &QWoOpacitySettingDialog::opacityChanged, this, [=](bool on, int alpha){
        resetWindowOpacity(on, alpha);
    });
    if(dlg.exec() == QDialog::Accepted+1) {
        QWoSetting::setWindowOpacity(dlg.opacityValue());
        QWoSetting::setWindowOpacityEnable(dlg.opacityTurnOn());
        resetWindowOpacity(dlg.opacityTurnOn(), dlg.opacityValue());
    }else{
        resetWindowOpacity(turnOn, level);
    }
}

void QWoMainWindow::onMenuFileAboutToShow()
{
    QWoShowerWidget *shower = activeShowerWidget();    
    QWoTermWidget *term = activeTermWidget();
    if(m_actLogSession) {
        m_actLogSession->setEnabled(term != nullptr);
        m_actLogSession->setChecked(term != nullptr && term->hasHistoryFile());
    }

    if(shower == nullptr) {
        ui->actionStopSession->setEnabled(false);
        ui->actionReconnectSession->setEnabled(false);
        ui->actionReconnectAllSession->setEnabled(false);
        return;
    }
    QWoShowerWidget::ESessionState state = shower->sessionState();
    if(state == QWoShowerWidget::eUnknow) {
        ui->actionStopSession->setEnabled(false);
        ui->actionReconnectSession->setEnabled(false);
        ui->actionReconnectAllSession->setEnabled(false);
    }else if(state == QWoShowerWidget::eDisconnected) {
        ui->actionStopSession->setEnabled(false);
        ui->actionReconnectSession->setEnabled(true);
        ui->actionReconnectAllSession->setEnabled(true);
    }else if(state == QWoShowerWidget::eOtherDisconnected) {
        ui->actionStopSession->setEnabled(true);
        ui->actionReconnectSession->setEnabled(false);
        ui->actionReconnectAllSession->setEnabled(true);
    }else if(state == QWoShowerWidget::eAllConnected) {
        ui->actionStopSession->setEnabled(true);
        ui->actionReconnectSession->setEnabled(false);
        ui->actionReconnectAllSession->setEnabled(false);
    }
}

void QWoMainWindow::onMenuLogAboutToShow()
{
    QWoShowerWidget *shower = activeShowerWidget();
    if(shower == nullptr) {
        ui->actionLogToFile->setEnabled(false);
        ui->actionStopLogFile->setEnabled(false);
        ui->actionStopAllLogFile->setEnabled(false);
        return;
    }

    QString pathLast = QWoSetting::value("histroy/lastSavePath").toString();
    ui->actionOpenLogFile->setDisabled(pathLast.isEmpty());
    ui->actionOpenLogDirectory->setDisabled(pathLast.isEmpty());

    QWoTermWidget *widget = activeTermWidget();
    if(widget == nullptr) {
        ui->actionLogToFile->setEnabled(false);
        ui->actionStopLogFile->setEnabled(false);
        ui->actionStopAllLogFile->setEnabled(false);
        return;
    }
    QWoShowerWidget::EHistoryFileState state = shower->historyFileState();
    if(state == QWoShowerWidget::eNever) {
        ui->actionLogToFile->setEnabled(false);
        ui->actionStopLogFile->setEnabled(false);
        ui->actionStopAllLogFile->setEnabled(false);
    }else if(state == QWoShowerWidget::eNoFile) {
        ui->actionLogToFile->setEnabled(true);
        ui->actionStopLogFile->setEnabled(false);
        ui->actionStopAllLogFile->setEnabled(false);
    }else if(state == QWoShowerWidget::eOtherNoFile) {
        ui->actionStopLogFile->setEnabled(true);
        ui->actionLogToFile->setEnabled(false);
        ui->actionStopAllLogFile->setEnabled(true);
    }else if(state == QWoShowerWidget::eAllHasFiles) {
        ui->actionLogToFile->setEnabled(false);
        ui->actionStopLogFile->setEnabled(true);
        ui->actionStopAllLogFile->setEnabled(true);
    }
}

void QWoMainWindow::onMenuEditAboutToShow()
{
    QWoTermWidget *widget = activeTermWidget();
    if(widget == nullptr) {
        ui->actionCopy->setEnabled(false);
        ui->actionPaste->setEnabled(false);
        ui->actionPasteSelectionText->setEnabled(false);

        ui->actionSelectAll->setEnabled(false);
        if(m_actCopyAll) {
            m_actCopyAll->setEnabled(false);
        }
        ui->actionFind->setEnabled(false);
        ui->actionFindNext->setEnabled(false);
        ui->actionFindPrevious->setEnabled(false);
        ui->actionFindAll->setEnabled(false);

        ui->actionClear->setEnabled(false);
        ui->actionClearHistory->setEnabled(false);
        ui->actionClearScreen->setEnabled(false);
        ui->actionClearAll->setEnabled(false);

        ui->actionResetWindowSize->setEnabled(false);
        return;
    }
    ui->actionCopy->setEnabled(widget->canCopy());
    ui->actionPaste->setEnabled(widget->canPaste());
    ui->actionPasteSelectionText->setEnabled(widget->canCopy() && !widget->readOnly());

    ui->actionSelectAll->setEnabled(true);
    if(m_actCopyAll) {
        m_actCopyAll->setEnabled(true);
    }
    ui->actionFind->setEnabled(true);
    ui->actionFindNext->setEnabled(true);
    ui->actionFindPrevious->setEnabled(true);
    ui->actionFindAll->setEnabled(true);

    ui->actionClear->setEnabled(true);
    ui->actionClearHistory->setEnabled(true);
    ui->actionClearScreen->setEnabled(true);
    ui->actionClearAll->setEnabled(true);

    ui->actionResetWindowSize->setEnabled(true);
}

void QWoMainWindow::onMenuViewAboutToShow()
{
    bool hasTerm = (activeTermWidget() != nullptr);
    if(ui->actionToolBar && ui->mainToolBar) {
        ui->actionToolBar->setChecked(ui->mainToolBar->isVisible());
    }
    if(m_actStatusBar && ui->statusBar) {
        m_actStatusBar->setChecked(ui->statusBar->isVisible());
    }
    if(ui->actionSessionList && m_sessionDock) {
        ui->actionSessionList->setChecked(m_sessionDock->isVisible());
    }
    if(m_actSftpDock && m_sftpDock) {
        m_actSftpDock->setChecked(m_sftpDock->isVisible());
    }
    if(m_actQuickCmdBar && m_quickCmdBar) {
        m_actQuickCmdBar->setChecked(m_quickCmdBar->isVisible());
    }
    if(m_actCmdInput && m_cmdInputWidget) {
        m_actCmdInput->setChecked(m_cmdInputWidget->isVisible());
    }
    if(m_viewEncodingMenu) {
        m_viewEncodingMenu->setEnabled(hasTerm);
    }
    if(m_actChooseFont) {
        m_actChooseFont->setEnabled(hasTerm);
    }
    if(m_actZoomIn) {
        m_actZoomIn->setEnabled(hasTerm);
    }
    if(m_actZoomOut) {
        m_actZoomOut->setEnabled(hasTerm);
    }
    if(m_actZoomReset) {
        m_actZoomReset->setEnabled(hasTerm);
    }
    if(m_actFullScreen) {
        m_actFullScreen->setChecked(isFullScreen());
    }
}

void QWoMainWindow::onMenuToolAboutToShow()
{

}

void QWoMainWindow::onMenuTabAboutToShow()
{
    int tabCount = m_tab->count();
    QWoShowerWidget *active = activeShowerWidget();
    if(m_actDuplicateTab) {
        m_actDuplicateTab->setEnabled(active != nullptr && active->showerType() != QWoShowerWidget::eSessionManager);
    }
    if(m_actNextTab) {
        m_actNextTab->setEnabled(tabCount > 1);
    }
    if(m_actPrevTab) {
        m_actPrevTab->setEnabled(tabCount > 1);
    }
    int idx = m_tab->currentIndex();
    if(idx < 0) {
        ui->actionTabClose->setEnabled(false);
        ui->actionLeftTabClose->setEnabled(false);
        ui->actionRightTabClose->setEnabled(false);
        ui->actionOtherTabClose->setEnabled(false);
        ui->actionAllTabClose->setEnabled(false);
        return;
    }
    ui->actionTabClose->setEnabled(true);
    ui->actionAllTabClose->setEnabled(true);
    ui->actionRightTabClose->setEnabled(idx != tabCount - 1);
    ui->actionLeftTabClose->setEnabled(idx != 0);
    ui->actionOtherTabClose->setEnabled(tabCount != 1);
}

void QWoMainWindow::onMenuWindowAboutToShow()
{
    Qt::WindowFlags flags = windowFlags();
    ui->actionTopAlway->setCheckable(true);
    ui->actionTopAlway->setChecked(flags.testFlag(Qt::WindowStaysOnTopHint));
    ui->actionTrayMode->setVisible(false);

#ifdef Q_OS_LINUX
    ui->actionTopAlway->setEnabled(false);
#endif
}

void QWoMainWindow::onMenuHelpAboutToShow()
{
    if(!ui->actionCheckUpdate) {
        return;
    }
    if(m_pendingUpdateManifest.isValid()
       && !QWoSetting::isVersionSkipped(m_pendingUpdateManifest.version)) {
        ui->actionCheckUpdate->setText(
            tr("Check for Updates (v%1 available)...").arg(m_pendingUpdateManifest.version));
        ui->actionCheckUpdate->setIcon(m_icoUpdateDot);
    } else {
        ui->actionCheckUpdate->setText(tr("Check for &Updates..."));
        ui->actionCheckUpdate->setIcon(QIcon());
    }
}

void QWoMainWindow::initUpdateBadge()
{
    if(m_btnUpdateBadge || !ui->menuBar) {
        return;
    }
    QPixmap pm(12, 12);
    pm.fill(Qt::transparent);
    {
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(245, 158, 11));
        p.drawEllipse(QRectF(2.0, 2.0, 8.0, 8.0));
    }
    m_icoUpdateDot = QIcon(pm);

    QToolButton *btn = new QToolButton(ui->menuBar);
    btn->setObjectName(QStringLiteral("updateBadgeBtn"));
    btn->setFocusPolicy(Qt::NoFocus);
    btn->setCursor(Qt::PointingHandCursor);
    btn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    btn->setAutoRaise(true);
    btn->setIcon(m_icoUpdateDot);
    btn->setIconSize(QSize(10, 10));
    btn->hide();
    QObject::connect(btn, SIGNAL(clicked()), this, SLOT(onUpdateBadgeClicked()));
    m_btnUpdateBadge = btn;
    refreshUpdateBadgeUi();
}

void QWoMainWindow::refreshUpdateBadgeUi()
{
    if(!m_btnUpdateBadge) {
        return;
    }
    const bool showBadge = m_pendingUpdateManifest.isValid()
        && !QWoSetting::isVersionSkipped(m_pendingUpdateManifest.version);
    if(!showBadge) {
        if(ui->menuBar && ui->menuBar->cornerWidget(Qt::TopRightCorner) == m_btnUpdateBadge) {
            ui->menuBar->setCornerWidget(nullptr, Qt::TopRightCorner);
        }
        m_btnUpdateBadge->hide();
        if(ui->menuBar) {
            ui->menuBar->updateGeometry();
            ui->menuBar->adjustSize();
        }
        return;
    }

    const bool isLightSkin = (QWoTheme::instance()->skinUniqueName() == QLatin1String("light"));
    const QString style = isLightSkin
        ? QStringLiteral(
            "QToolButton#updateBadgeBtn {"
            "  background-color: rgba(217, 119, 6, 30);"
            "  color: #b45309;"
            "  border: 1px solid rgba(217, 119, 6, 115);"
            "  border-radius: 9px;"
            "  padding: 1px 8px;"
            "  margin: 1px 6px 1px 4px;"
            "  min-height: 0px;"
            "  font-size: 8.5pt;"
            "  font-weight: 600;"
            "}"
            "QToolButton#updateBadgeBtn:hover {"
            "  background-color: rgba(217, 119, 6, 56);"
            "}")
        : QStringLiteral(
            "QToolButton#updateBadgeBtn {"
            "  background-color: rgba(245, 158, 11, 42);"
            "  color: #fbbf24;"
            "  border: 1px solid rgba(245, 158, 11, 120);"
            "  border-radius: 9px;"
            "  padding: 1px 8px;"
            "  margin: 1px 6px 1px 4px;"
            "  min-height: 0px;"
            "  font-size: 8.5pt;"
            "  font-weight: 600;"
            "}"
            "QToolButton#updateBadgeBtn:hover {"
            "  background-color: rgba(245, 158, 11, 74);"
            "}");
    m_btnUpdateBadge->setStyleSheet(style);
    m_btnUpdateBadge->setText(tr("New version v%1").arg(m_pendingUpdateManifest.version));
    m_btnUpdateBadge->setToolTip(tr("FOSTerm v%1 is available. Click to view release notes and upgrade.")
                                     .arg(m_pendingUpdateManifest.version));
    m_btnUpdateBadge->adjustSize();
    if(ui->menuBar && ui->menuBar->cornerWidget(Qt::TopRightCorner) != m_btnUpdateBadge) {
        ui->menuBar->setCornerWidget(m_btnUpdateBadge, Qt::TopRightCorner);
    }
    m_btnUpdateBadge->show();
    if(ui->menuBar) {
        ui->menuBar->updateGeometry();
        ui->menuBar->adjustSize();
    }
}

void QWoMainWindow::onLanguageMenuAboutToShow()
{
    if(!m_menuLanguage) {
        return;
    }
    m_menuLanguage->clear();
    QMap<QString, QString> langs = QWoSetting::allLanguages();
    QString currentFile = QWoSetting::languageFileName();
    QActionGroup *grp = new QActionGroup(m_menuLanguage);
    grp->setExclusive(true);
    for(auto it = langs.constBegin(); it != langs.constEnd(); ++it) {
        QAction *act = m_menuLanguage->addAction(it.key());
        act->setCheckable(true);
        act->setChecked(it.value() == currentFile);
        act->setData(it.value());
        grp->addAction(act);
    }
}

void QWoMainWindow::onLanguageActionTriggered(QAction *action)
{
    if(!action) {
        return;
    }
    QString targetFile = action->data().toString();
    if(targetFile.isEmpty() || targetFile == QWoSetting::languageFileName()) {
        return;
    }
    QWoSetting::setLanguageFileName(targetFile);
    if(QKxMessageBox::warning(this, tr("Configure information"),
                              tr("The configure has been changed, restart application to take effect right now."),
                              QMessageBox::Yes | QMessageBox::No) == QMessageBox::Yes) {
        saveLastState();
        QString path = QCoreApplication::instance()->applicationFilePath();
        if(QKxProcessLaunch::startDetached(path)) {
            QMetaObject::invokeMethod(QCoreApplication::instance(), "quit", Qt::QueuedConnection);
        }
    }
}

void QWoMainWindow::initMenuBar()
{
    ui->menuBar->setNativeMenuBar(false);
    QObject::connect(ui->menuFile, SIGNAL(aboutToShow()), this, SLOT(onMenuFileAboutToShow()));
    QObject::connect(ui->menuLog, SIGNAL(aboutToShow()), this, SLOT(onMenuLogAboutToShow()));
    QObject::connect(ui->menuEdit, SIGNAL(aboutToShow()), this, SLOT(onMenuEditAboutToShow()));
    QObject::connect(ui->menuView, SIGNAL(aboutToShow()), this, SLOT(onMenuViewAboutToShow()));
    QObject::connect(ui->menuTool, SIGNAL(aboutToShow()), this, SLOT(onMenuToolAboutToShow()));
    QObject::connect(ui->menuTab, SIGNAL(aboutToShow()), this, SLOT(onMenuTabAboutToShow()));
    QObject::connect(ui->menuWindow, SIGNAL(aboutToShow()), this, SLOT(onMenuWindowAboutToShow()));
    QObject::connect(ui->menuHelp, SIGNAL(aboutToShow()), this, SLOT(onMenuHelpAboutToShow()));

    QObject::connect(ui->menuRecent, SIGNAL(aboutToShow()), this, SLOT(onRecentMenuAboutToShow()));
    QObject::connect(ui->actionQuickConnect, SIGNAL(triggered()), this, SLOT(onActionQuickConnectTriggered()));
    QObject::connect(ui->actionSessionManagerTab, SIGNAL(triggered()), this, SLOT(onActionSessionManagerTabTriggered()));
    QObject::connect(ui->actionSessionNew, SIGNAL(triggered()), this, SLOT(onActionNewTriggered()));
    QObject::connect(ui->actionOpenRemote, SIGNAL(triggered()), this, SLOT(onActionOpenRemoteTriggered()));
    QObject::connect(ui->actionOpenRemote2, SIGNAL(triggered()), this, SLOT(onActionOpenRemoteTriggered()));
    QObject::connect(ui->actionOpenLocal, SIGNAL(triggered()), this, SLOT(onActionOpenLocalTriggered()));
    m_menuLocalShells = new QMenu(tr("Local Shell / WSL"), ui->menuOpen);
    m_menuLocalShells->setIcon(QIcon("../private/skins/black/console.png"));
    ui->menuOpen->insertMenu(ui->actionOpenSerialport, m_menuLocalShells);
    QObject::connect(m_menuLocalShells, &QMenu::aboutToShow, this, [=]() {
        populateLocalShellMenu(m_menuLocalShells);
    });
    QObject::connect(ui->actionOpenSerialport, SIGNAL(triggered()), this, SLOT(onActionOpenSerialportTriggered()));
    QObject::connect(ui->actionBackup, SIGNAL(triggered()), this, SLOT(onActionBackupTriggered()));
    QObject::connect(ui->actionRestore, SIGNAL(triggered()), this, SLOT(onActionRestoreTriggered()));
    QObject::connect(ui->actionMigrate, SIGNAL(triggered()), this, SLOT(onActionMigrateTriggered()));
    QObject::connect(ui->actionExit, SIGNAL(triggered()), this, SLOT(onActionExitTriggered()));
    ui->actionToolBar->setCheckable(true);
    ui->actionToolBar->setChecked(ui->mainToolBar ? ui->mainToolBar->isVisible() : true);
    QObject::connect(ui->actionToolBar, SIGNAL(triggered()), this, SLOT(onActionToolbarTriggered()));
    ui->actionSessionList->setText(tr("Left Sidebar"));
    ui->actionSessionList->setCheckable(true);
    ui->actionSessionList->setChecked(m_sessionDock ? m_sessionDock->isVisible() : true);
    QObject::connect(ui->actionSessionList, SIGNAL(triggered()), this, SLOT(onActionSessionListTriggered()));
    QObject::connect(ui->actionTTYOptions, SIGNAL(triggered()), this, SLOT(onActionTTYOptionsTriggered()));
    QObject::connect(ui->actionVNCOptions, SIGNAL(triggered()), this, SLOT(onActionVNCOptionsTriggered()));
    QObject::connect(ui->actionRDPOptions, SIGNAL(triggered()), this, SLOT(onActionRDPOptionsTriggered()));
    QObject::connect(ui->actionFtpOptions, SIGNAL(triggered()), this, SLOT(onActionFtpOptionsTriggered()));
    QObject::connect(ui->actionSystemOptions, SIGNAL(triggered()), this, SLOT(onActionSystemOptionsTriggered()));
    m_menuLanguage = new QMenu(tr("Language"), ui->menuTool);
    ui->menuTool->insertMenu(ui->actionSystemOptions, m_menuLanguage);
    QObject::connect(m_menuLanguage, SIGNAL(aboutToShow()), this, SLOT(onLanguageMenuAboutToShow()));
    QObject::connect(m_menuLanguage, SIGNAL(triggered(QAction*)), this, SLOT(onLanguageActionTriggered(QAction*)));
    QObject::connect(ui->actionIdentityManage, SIGNAL(triggered()), this, SLOT(onActionSshKeyManageTriggered()));
    QObject::connect(ui->actionCheckUpdate, SIGNAL(triggered()), this, SLOT(onActionCheckUpdateTriggered()));
    QObject::connect(ui->actionAbout, SIGNAL(triggered()), this, SLOT(onActionAboutTriggered()));
    initUpdateBadge();
    QObject::connect(ui->actionRestart, SIGNAL(triggered()), this, SLOT(onActionRestartOptionsTriggered()));

    QObject::connect(ui->actionPlaybooks, SIGNAL(triggered()), this, SLOT(onActionPlaybookOptionsTriggered()));

    QObject::connect(ui->actionAdministrator, SIGNAL(triggered()), this, SLOT(onActionAdminTriggered()));
    ui->actionAdministrator->setEnabled(QKxVer::instance()->isFullFeather());

    //File
    ui->actionLogToFile->setText(tr("Start Logging (From Now)..."));
    ui->actionStopLogFile->setText(tr("Stop Logging"));
    m_actLogSession = new QAction(tr("Log Session (From Now)"), this);
    m_actLogSession->setCheckable(true);
    QObject::connect(m_actLogSession, SIGNAL(triggered()), this, SLOT(onToggleLogSession()));
    if(ui->menuLog && ui->menuLog->menuAction()) {
        ui->menuFile->insertAction(ui->menuLog->menuAction(), m_actLogSession);
    }else{
        ui->menuFile->addAction(m_actLogSession);
    }
#ifdef FOSTERM_ENABLE_WEBVIEW2
    QAction *actNewBrowser = new QAction(QIcon("../private/skins/black/link.png"), tr("New Browser Tab"), this);
    QObject::connect(actNewBrowser, &QAction::triggered, this, [this]() {
        m_shower->openWebBrowser();
    });
    ui->menuFile->insertAction(m_actLogSession, actNewBrowser);
#endif
    QObject::connect(ui->actionStopSession, SIGNAL(triggered()), this, SLOT(onActionStopSessionTriggered()));
    QObject::connect(ui->actionReconnectSession, SIGNAL(triggered()), this, SLOT(onActionReconnectSessionTriggered()));
    QObject::connect(ui->actionReconnectAllSession, SIGNAL(triggered()), this, SLOT(onActionReconnectAllSessionTriggered()));
    QObject::connect(ui->actionLogToFile, SIGNAL(triggered()), this, SLOT(onActionLogToFileTriggered()));
    QObject::connect(ui->actionStopLogFile, SIGNAL(triggered()), this, SLOT(onActionStopLogFileTriggered()));
    QObject::connect(ui->actionStopAllLogFile, SIGNAL(triggered()), this, SLOT(onActionStopAllLogFileTriggered()));
    QObject::connect(ui->actionOpenLogFile, SIGNAL(triggered()), this, SLOT(onActionOpenLogFileTriggered()));
    QObject::connect(ui->actionOpenLogDirectory, SIGNAL(triggered()), this, SLOT(onActionOpenLogDirectoryTriggered()));

    //Edit
    QObject::connect(ui->actionCopy, SIGNAL(triggered()), this, SLOT(onActionCopyTriggered()));
    QObject::connect(ui->actionPaste, SIGNAL(triggered()), this, SLOT(onActionPasteTriggered()));
    QObject::connect(ui->actionPasteSelectionText, SIGNAL(triggered()), this, SLOT(onActionPasteSelectionTextTriggered()));
    ui->actionSelectAll->setText(tr("Select All (Ctrl+Shift+A)"));
    QObject::connect(ui->actionSelectAll, SIGNAL(triggered()), this, SLOT(onActionSelectAllTriggered()));
    m_actCopyAll = new QAction(QIcon("../private/skins/black/copy.png"), tr("Copy All Session Content"), this);
    QObject::connect(m_actCopyAll, SIGNAL(triggered()), this, SLOT(onActionCopyAllTriggered()));
    ui->menuEdit->insertAction(ui->actionFind, m_actCopyAll);
    QObject::connect(ui->actionFind, SIGNAL(triggered()), this, SLOT(onActionFindTriggered()));
    QObject::connect(ui->actionFindNext, SIGNAL(triggered()), this, SLOT(onActionFindNextTriggered()));
    QObject::connect(ui->actionFindPrevious, SIGNAL(triggered()), this, SLOT(onActionFindPreviousTriggered()));
    QObject::connect(ui->actionFindAll, SIGNAL(triggered()), this, SLOT(onActionFindAllTriggered()));
    QObject::connect(ui->actionClearScreen, SIGNAL(triggered()), this, SLOT(onActionClearScreenTriggered()));
    QObject::connect(ui->actionClearHistory, SIGNAL(triggered()), this, SLOT(onActionClearHistoryTriggered()));
    QObject::connect(ui->actionClearAll, SIGNAL(triggered()), this, SLOT(onActionClearAllTriggered()));    
    QObject::connect(ui->actionResetWindowSize, SIGNAL(triggered()), this, SLOT(onActionResetWindowSizeTriggered()));

    //Tab
    ui->actionTabClose->setText(tr("Close Current Tab (Ctrl+Shift+W / Ctrl+F4)"));
    QObject::connect(ui->actionTabClose, SIGNAL(triggered()), this, SLOT(onActionTabCloseTriggered()));
    QObject::connect(ui->actionLeftTabClose, SIGNAL(triggered()), this, SLOT(onActionLeftTabCloseTriggered()));
    QObject::connect(ui->actionRightTabClose, SIGNAL(triggered()), this, SLOT(onActionRightTabCloseTriggered()));
    QObject::connect(ui->actionOtherTabClose, SIGNAL(triggered()), this, SLOT(onActionOtherTabCloseTriggered()));
    QObject::connect(ui->actionAllTabClose, SIGNAL(triggered()), this, SLOT(onActionAllTabCloseTriggered()));
    ui->menuTab->addSeparator();
    m_actDuplicateTab = ui->menuTab->addAction(QIcon("../private/skins/black/copy.png"), tr("Duplicate Tab (Ctrl+Shift+D)"), this, SLOT(onDuplicateCurrentTab()));
    m_actSessionOptions = ui->menuTab->addAction(QIcon("../private/skins/black/setting.png"), tr("Session Options... (Alt+O)"), this, SLOT(onSessionOptions()));
    m_actNextTab = ui->menuTab->addAction(tr("Next Tab (Ctrl+Tab)"), this, SLOT(onSwitchToNextTab()));
    m_actPrevTab = ui->menuTab->addAction(tr("Previous Tab (Ctrl+Shift+Tab)"), this, SLOT(onSwitchToPrevTab()));

    // View -> Tool Bar, Status Bar | Left Sidebar, Right Sidebar, Quick Command Bar | Status Bar Buttons
    m_actStatusBar = new QAction(tr("Status Bar"), this);
    m_actStatusBar->setCheckable(true);
    m_actStatusBar->setChecked(QWoSetting::value("statusBar/visible", true).toBool());
    QObject::connect(m_actStatusBar, SIGNAL(triggered()), this, SLOT(onActionStatusBarTriggered()));
    ui->menuView->insertAction(ui->actionSessionList, m_actStatusBar);
    ui->menuView->insertSeparator(ui->actionSessionList);

    m_actSftpDock = ui->menuView->addAction(QIcon("../private/skins/black/layout.png"), tr("Right Sidebar"), this, SLOT(onToggleSftpDock()));
    m_actSftpDock->setCheckable(true);
    m_actSftpDock->setChecked(false);

    m_actQuickCmdBar = ui->menuView->addAction(tr("Quick Command Bar"));
    m_actQuickCmdBar->setCheckable(true);
    m_actQuickCmdBar->setChecked(QWoSetting::value("quickCommandBar/visible", true).toBool());
    QObject::connect(m_actQuickCmdBar, SIGNAL(triggered(bool)), this, SLOT(onToggleQuickCommandBar(bool)));

    m_actCmdInput = ui->menuView->addAction(tr("Command Input Window"));
    m_actCmdInput->setCheckable(true);
    m_actCmdInput->setChecked(QWoSetting::value("commandInput/visible", false).toBool());
    QObject::connect(m_actCmdInput, SIGNAL(triggered(bool)), this, SLOT(onToggleCommandInput(bool)));

    ui->menuView->addSeparator();
    m_viewQuickButtonsMenu = ui->menuView->addMenu(tr("Status Bar Buttons"));
    QObject::connect(m_viewQuickButtonsMenu, &QMenu::aboutToShow, this, [=]() {
        populateBottomQuickMenu(m_viewQuickButtonsMenu);
    });
    ui->menuView->addSeparator();
    m_viewEncodingMenu = ui->menuView->addMenu(tr("Character Encoding"));
    QObject::connect(m_viewEncodingMenu, &QMenu::aboutToShow, this, [=]() {
        populateEncodingMenu(m_viewEncodingMenu);
    });
    m_actChooseFont = ui->menuView->addAction(tr("Font..."), this, SLOT(onChooseTerminalFont()));
    ui->menuView->addSeparator();
    m_actZoomIn = ui->menuView->addAction(tr("Zoom In"), this, SLOT(onZoomIn()));
    m_actZoomOut = ui->menuView->addAction(tr("Zoom Out"), this, SLOT(onZoomOut()));
    m_actZoomReset = ui->menuView->addAction(tr("Reset Zoom"), this, SLOT(onZoomReset()));
    ui->menuView->addSeparator();
    m_actFullScreen = ui->menuView->addAction(tr("Full Screen"), this, SLOT(onToggleFullScreen()));
    m_actFullScreen->setCheckable(true);

    // Tool
    QObject::connect(ui->actionTunnel, SIGNAL(triggered()), this, SLOT(onActionTunnelTriggered()));

    //Window
    QObject::connect(ui->actionTopAlway, SIGNAL(triggered()), this, SLOT(onActionTopAlwayTriggered()));
    QObject::connect(ui->actionTrayMode, SIGNAL(triggered()), this, SLOT(onActionTrayModeTriggered()));
    QObject::connect(ui->actionTranslucent, SIGNAL(triggered()), this, SLOT(onActionTranslucentTriggered()));


}

void QWoMainWindow::initToolBar()
{
    QToolBar *tool = ui->mainToolBar;
    tool->setWindowTitle(tr("Toolbar"));
    tool->setMovable(false);
    tool->setIconSize(QSize(16, 16));
    if(QAction *actToggle = tool->toggleViewAction()) {
        QObject::connect(actToggle, &QAction::triggered, this, [this](bool checked) {
            QWoSetting::setValue("toolbar/visible", checked);
            if(ui->actionToolBar) {
                ui->actionToolBar->setChecked(checked);
            }
        });
    }

    // Group 1: Sessions & Quick Connect
    QPushButton *btn = new QPushButton(QIcon("../private/skins/black/nodes.png"), tr("Sessions"), tool);
    btn->setFlat(true);
    btn->setObjectName("btnOpen");
    {
        QKxButtonAssist *btnAssist = new QKxButtonAssist("../private/skins/black/arrowdown.png", btn);
        QObject::connect(btnAssist, SIGNAL(pressed(QToolButton*)), this, SLOT(onButtonAssistClicked(QToolButton*)));
        QObject::connect(btn, SIGNAL(clicked()), this, SLOT(onOpenSessionManagerTab()));
        tool->addWidget(btn);
    }

    {
        QPushButton *btnQuick = new QPushButton(QIcon("../private/skins/black/connect.png"), tr("Quick"), tool);
        btnQuick->setFlat(true);
        btnQuick->setObjectName("btnQuickConnect");
        btnQuick->setToolTip(tr("Quick Connect (Alt+Q)"));
        QKxButtonAssist *quickAssist = new QKxButtonAssist("../private/skins/black/arrowdown.png", btnQuick);
        QObject::connect(quickAssist, SIGNAL(pressed(QToolButton*)), this, SLOT(onQuickConnectAssistClicked(QToolButton*)));
        QObject::connect(btnQuick, SIGNAL(clicked()), this, SLOT(onQuickConnect()));
        tool->addWidget(btnQuick);
    }

    {
        QPushButton *btnNew = new QPushButton(QIcon("../private/skins/black/add2.png"), tr("New"), tool);
        btnNew->setFlat(true);
        QObject::connect(btnNew, SIGNAL(clicked()), this, SLOT(onNewSession()));
        tool->addWidget(btnNew);
    }

    {
        QPushButton *btnHist = new QPushButton(QIcon("../private/skins/black/history.png"), tr("History"), tool);
        btnHist->setFlat(true);
        btnHist->setObjectName("btnHistory");
        QMenu *menu = new QMenu(btnHist);
        QObject::connect(menu, SIGNAL(aboutToShow()), this, SLOT(onRecentMenuAboutToShow()));
        btnHist->setMenu(menu);
        tool->addWidget(btnHist);
    }

    tool->addSeparator();

    // Group 2: Layout & Split
    {
        QPushButton *btnDock = new QPushButton(QIcon("../private/skins/black/layout.png"), tr("Left"), tool);
        btnDock->setFlat(true);
        btnDock->setToolTip(tr("Toggle Left Sidebar"));
        QObject::connect(btnDock, SIGNAL(clicked()), this, SLOT(onLayout()));
        tool->addWidget(btnDock);
        m_btnToolLeftDock = btnDock;
    }

    {
        QPushButton *btnSftpDock = new QPushButton(QIcon("../private/skins/black/layout.png"), tr("Right"), tool);
        btnSftpDock->setFlat(true);
        btnSftpDock->setToolTip(tr("Toggle Right Sidebar"));
        QObject::connect(btnSftpDock, SIGNAL(clicked()), this, SLOT(onToggleSftpDock()));
        m_actToolRightDock = tool->addWidget(btnSftpDock);
        m_btnToolRightDock = btnSftpDock;
    }

    {
        QPushButton *btnMerge = new QPushButton(QIcon("../private/skins/black/merge.png"), tr("Merge"), tool);
        btnMerge->setFlat(true);
        btnMerge->setToolTip(tr("Merge Right Tab into Split Pane"));
        QObject::connect(btnMerge, SIGNAL(clicked()), this, SLOT(onTabMergeButtonClicked()));
        tool->addWidget(btnMerge);
        m_btnTabMerge = btnMerge;
    }

    {
        QPushButton *btnSeparate = new QPushButton(QIcon("../private/skins/black/seperate.png"), tr("Separate"), tool);
        btnSeparate->setFlat(true);
        btnSeparate->setToolTip(tr("Restore Merged Split Panes to Separate Tabs"));
        QObject::connect(btnSeparate, SIGNAL(clicked()), this, SLOT(onTabSeperateButtonClicked()));
        tool->addWidget(btnSeparate);
        m_btnTabSeparate = btnSeparate;
    }

    tool->addSeparator();

    // Group 3: Tools
    {
        QPushButton *btnTunnel = new QPushButton(QIcon("../private/skins/black/magento.png"), tr("Tunnel"), tool);
        btnTunnel->setFlat(true);
        QObject::connect(btnTunnel, SIGNAL(clicked()), this, SLOT(onTunnelButtonClicked()));
        tool->addWidget(btnTunnel);
    }

    {
        QPushButton *btnPlay = new QPushButton(QIcon("../private/skins/black/js.png"), tr("Playbooks"), tool);
        btnPlay->setFlat(true);
        QObject::connect(btnPlay, SIGNAL(clicked()), this, SLOT(onPlaybookButtonClicked()));
        tool->addWidget(btnPlay);
    }

    // Right-aligned expanding spacer + WindTerm-style Quick URI / Filter Box
    {
        QWidget *spacer = new QWidget(tool);
        spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        spacer->setStyleSheet("background: transparent;");
        tool->addWidget(spacer);

        QLineEdit *input = new QKxFilterLineEdit(tool);
        input->setMinimumWidth(140);
        input->setMaximumWidth(340);
        input->setPlaceholderText(tr("Quick connect (user@host:port) or search..."));
        input->setObjectName(QStringLiteral("filterBox"));
        tool->addWidget(input);
        QObject::connect(input, SIGNAL(createArrived(QString)), this, SLOT(onFilterCreateArrived(QString)));
        QObject::connect(input, SIGNAL(editArrived(QString)), this, SLOT(onFilterEditArrived(QString)));
        QObject::connect(input, SIGNAL(targetArrived(QString,int)), this, SLOT(onFilterArrivedArrived(QString,int)));
        QObject::connect(input, SIGNAL(quickConnectArrived(QString)), this, SLOT(onFilterQuickConnectArrived(QString)));
    }
}

void QWoMainWindow::initTabShortcuts()
{
    // Use an application-level event filter so shortcuts work reliably even when
    // terminal widgets (QKxTermItem) have focus and never suffer from Qt Ctrl+Shift+Tab
    // / Key_Backtab QShortcutMap ambiguity or send raw control bytes to remote shells.
    if(QCoreApplication::instance()) {
        QCoreApplication::instance()->installEventFilter(this);
    }
    applyCustomShortcuts();
}

void QWoMainWindow::applyGlobalInputPreferences()
{
    const QIcon appIcon = QWoSetting::appWindowIcon();
    QApplication::setWindowIcon(appIcon);
    setWindowIcon(appIcon);
    applyWindowsAppIcon(false);
    m_tabHoverSwitchDelayMs = QWoSetting::tabHoverSwitchDelayMs();
    if(m_tabHoverSwitchDelayMs <= 0) {
        cancelTabHoverSwitch();
    }
    m_tabActivityHighlightEnabled = QWoSetting::tabOutputActivityHighlight();
    m_tabActivityStyle = QWoSetting::tabOutputActivityStyle();
    if(m_tab) {
        m_tab->setProperty("tabOutputActivityStyle", m_tabActivityStyle);
    }
    if(!m_tabActivityHighlightEnabled) {
        clearAllTabOutputActivity();
    }else if(m_tab) {
        for(int i = 0; i < m_tab->count(); ++i) {
            refreshTabVisualState(i);
        }
    }
    const bool newPerTabSidebar = QWoSetting::perTabSidebarState();
    if(newPerTabSidebar != m_perTabSidebarState) {
        QWoShowerWidget *w = activeShowerWidget();
        const bool isSshTab = (qobject_cast<QWoSshTermWidgetImpl*>(w) != nullptr);
        QDockWidget *sftpDock = activeSftpDock();
        if(!newPerTabSidebar) {
            if(m_sessionDock) {
                if(sftpDock == m_sessionDock) {
                    if(isSshTab) {
                        m_defaultSftpDockVisible = m_sessionDock->isVisible();
                    }
                }else{
                    m_defaultLeftDockVisible = m_sessionDock->isVisible();
                }
            }
            if(m_sftpDock) {
                if(sftpDock == m_sftpDock) {
                    if(isSshTab) {
                        m_defaultSftpDockVisible = m_sftpDock->isVisible();
                    }
                }else{
                    m_defaultRightDockVisible = m_sftpDock->isVisible();
                }
            }
        }
        m_perTabSidebarState = newPerTabSidebar;
        m_tabDockStates.clear();
        applyDockStateForCurrentTab();
    }
    QList<QPointer<QWoTermWidget>> all = QWoTermWidget::termsAll();
    for(int i = 0; i < all.size(); ++i) {
        QWoTermWidget *t = all.at(i);
        if(t) {
            t->applyGlobalInputPreferences();
        }
    }
}

QWidget *QWoMainWindow::sidePanelWidget(const QString &id)
{
    if(id == QLatin1String("sessions")) {
        return m_sessions;
    }
    if(id == QLatin1String("sftp")) {
        return m_sftpPanel;
    }
    if(id == QLatin1String("quickconnect")) {
        if(m_quickConnectSideHost == nullptr) {
            m_quickConnectSideHost = new QScrollArea(this);
            m_quickConnectSideHost->setObjectName("quickConnectSideHost");
            m_quickConnectSideHost->setWidgetResizable(true);
            m_quickConnectSideHost->setFrameShape(QFrame::NoFrame);
            m_quickConnectSide = new QWoQuickConnectWidget(true, m_quickConnectSideHost);
            m_quickConnectSideHost->setWidget(m_quickConnectSide);
            QObject::connect(m_quickConnectSide, SIGNAL(readyToConnect(QString,int)), this, SLOT(onSessionReadyToConnect(QString,int)));
            QObject::connect(m_quickConnectSide, SIGNAL(openLocalShellRequested()), this, SLOT(onOpenLocalSession()));
            QObject::connect(m_quickConnectSide, SIGNAL(openLocalShellWithCommandRequested(QString,QString)), this, SLOT(onOpenLocalShellProfile(QString,QString)));
            QObject::connect(m_quickConnectSide, SIGNAL(openSerialPortRequested(QString)), this, SLOT(onOpenSerialPort(QString)));
        }
        return m_quickConnectSideHost;
    }
    return nullptr;
}

void QWoMainWindow::updateSidebarChromeLabels()
{
    if(m_sessionDock) {
        m_sessionDock->setWindowTitle(tr("Left Sidebar"));
    }
    if(m_sftpDock) {
        m_sftpDock->setWindowTitle(tr("Right Sidebar"));
        if(QAction *act = m_sftpDock->toggleViewAction()) {
            act->setVisible(true);
        }
    }
    if(m_btnToolLeftDock) {
        m_btnToolLeftDock->setText(tr("Left"));
        m_btnToolLeftDock->setToolTip(tr("Toggle Left Sidebar"));
    }
    if(m_actToolRightDock) {
        m_actToolRightDock->setVisible(true);
    }
    if(m_btnToolRightDock) {
        m_btnToolRightDock->setIcon(QIcon("../private/skins/black/layout.png"));
        m_btnToolRightDock->setText(tr("Right"));
        m_btnToolRightDock->setToolTip(tr("Toggle Right Sidebar"));
    }
    if(m_btnStatusDock) {
        m_btnStatusDock->setText(tr("Left"));
        m_btnStatusDock->setToolTip(tr("Toggle Left Sidebar"));
    }
    if(m_btnStatusSftpDock) {
        m_btnStatusSftpDock->setIcon(QIcon("../private/skins/black/layout.png"));
        m_btnStatusSftpDock->setText(tr("Right"));
        m_btnStatusSftpDock->setToolTip(tr("Toggle Right Sidebar"));
        m_btnStatusSftpDock->setChecked(m_sftpDock != nullptr && m_sftpDock->isVisible());
    }
    if(m_actSftpDock) {
        m_actSftpDock->setIcon(QIcon("../private/skins/black/layout.png"));
        m_actSftpDock->setText(tr("Right Sidebar"));
        m_actSftpDock->setVisible(true);
        m_actSftpDock->setChecked(m_sftpDock != nullptr && m_sftpDock->isVisible());
    }
}

void QWoMainWindow::updateSftpPanelActiveState()
{
    if(m_sftpPanel == nullptr) {
        return;
    }
    bool active = false;
    if(m_leftSideContainer && m_sessionDock && m_sessionDock->isVisible()
       && m_leftSideContainer->currentPanelId() == QLatin1String("sftp")) {
        active = true;
    }else if(m_rightSideContainer && m_sftpDock && m_sftpDock->isVisible()
             && m_rightSideContainer->currentPanelId() == QLatin1String("sftp")) {
        active = true;
    }
    m_sftpPanel->setPanelActive(active);
}

bool QWoMainWindow::sidePanelMeta(const QString &id, QString &title, QString &iconPath) const
{
    if(id == QLatin1String("sessions")) {
        title = tr("Sessions");
        iconPath = QStringLiteral("../private/skins/black/nodes.png");
        return true;
    }
    if(id == QLatin1String("sftp")) {
        title = tr("SFTP");
        iconPath = QStringLiteral("../private/skins/black/sftp.png");
        return true;
    }
    if(id == QLatin1String("quickconnect")) {
        title = tr("Quick Connect");
        iconPath = QStringLiteral("../private/skins/black/connect.png");
        return true;
    }
    return false;
}

void QWoMainWindow::syncOtherSidePanelHints()
{
    if(m_leftSideContainer && m_rightSideContainer) {
        m_leftSideContainer->setOtherSidePanelIds(m_rightSideContainer->panelIds());
        m_rightSideContainer->setOtherSidePanelIds(m_leftSideContainer->panelIds());
    }
}

void QWoMainWindow::saveSidebarLayout()
{
    if(m_leftSideContainer == nullptr || m_rightSideContainer == nullptr) {
        return;
    }
    QWoSetting::setWindTermSidePanels(false, m_leftSideContainer->panelIds());
    QWoSetting::setWindTermSidePanels(true, m_rightSideContainer->panelIds());
    QWoSetting::setWindTermActiveSidePanel(false, m_leftSideContainer->currentPanelId());
    QWoSetting::setWindTermActiveSidePanel(true, m_rightSideContainer->currentPanelId());
    syncOtherSidePanelHints();
}

void QWoMainWindow::initFlexibleSidebars()
{
    QList<QWoSideDockContainer::PanelMeta> metas;
    const QStringList allIds = {QStringLiteral("sessions"), QStringLiteral("sftp"), QStringLiteral("quickconnect")};
    for(const QString &id : allIds) {
        QString title, iconPath;
        if(sidePanelMeta(id, title, iconPath)) {
            metas.append({id, title, iconPath});
        }
    }

    if(m_leftSideContainer == nullptr) {
        m_leftSideContainer = new QWoSideDockContainer(false, this);
        m_leftSideContainer->setAvailablePanels(metas);
        QObject::connect(m_leftSideContainer, &QWoSideDockContainer::panelToggleRequested, this, [=](const QString &id, bool checked) {
            onSidePanelToggleRequested(false, id, checked);
        });
        QObject::connect(m_leftSideContainer, &QWoSideDockContainer::movePanelToOppositeRequested, this, [=](const QString &id) {
            onSidePanelMoveOppositeRequested(false, id);
        });
        QObject::connect(m_leftSideContainer, &QWoSideDockContainer::swapSidebarsRequested, this, [=]() {
            onSwapSidebarsRequested();
        });
        QObject::connect(m_leftSideContainer, &QWoSideDockContainer::currentPanelChanged, this, [=](const QString &id) {
            onSidePanelCurrentChanged(false, id);
        });
    }
    if(m_rightSideContainer == nullptr) {
        m_rightSideContainer = new QWoSideDockContainer(true, this);
        m_rightSideContainer->setAvailablePanels(metas);
        QObject::connect(m_rightSideContainer, &QWoSideDockContainer::panelToggleRequested, this, [=](const QString &id, bool checked) {
            onSidePanelToggleRequested(true, id, checked);
        });
        QObject::connect(m_rightSideContainer, &QWoSideDockContainer::movePanelToOppositeRequested, this, [=](const QString &id) {
            onSidePanelMoveOppositeRequested(true, id);
        });
        QObject::connect(m_rightSideContainer, &QWoSideDockContainer::swapSidebarsRequested, this, [=]() {
            onSwapSidebarsRequested();
        });
        QObject::connect(m_rightSideContainer, &QWoSideDockContainer::currentPanelChanged, this, [=](const QString &id) {
            onSidePanelCurrentChanged(true, id);
        });
    }

    {
        const QSignalBlocker leftBlocker(m_leftSideContainer);
        const QSignalBlocker rightBlocker(m_rightSideContainer);

        m_leftSideContainer->takeAllPanels(this);
        m_rightSideContainer->takeAllPanels(this);

        QStringList leftIds = QWoSetting::windTermSidePanels(false);
        QStringList rightIds = QWoSetting::windTermSidePanels(true);
        if(leftIds.isEmpty() && rightIds.isEmpty()) {
            leftIds << QStringLiteral("sessions");
            rightIds << QStringLiteral("sftp");
        }

        QSet<QString> placed;
        for(const QString &id : leftIds) {
            QString title, iconPath;
            if(!placed.contains(id) && sidePanelMeta(id, title, iconPath)) {
                if(QWidget *w = sidePanelWidget(id)) {
                    m_leftSideContainer->addPanel(id, title, iconPath, w);
                    placed.insert(id);
                }
            }
        }
        for(const QString &id : rightIds) {
            QString title, iconPath;
            if(!placed.contains(id) && sidePanelMeta(id, title, iconPath)) {
                if(QWidget *w = sidePanelWidget(id)) {
                    m_rightSideContainer->addPanel(id, title, iconPath, w);
                    placed.insert(id);
                }
            }
        }

        QString leftActive = QWoSetting::windTermActiveSidePanel(false);
        if(!leftActive.isEmpty()) {
            m_leftSideContainer->setCurrentPanel(leftActive);
        }
        QString rightActive = QWoSetting::windTermActiveSidePanel(true);
        if(!rightActive.isEmpty()) {
            m_rightSideContainer->setCurrentPanel(rightActive);
        }
    }

    if(m_sessionDock) {
        m_sessionDock->setWidget(m_leftSideContainer);
        m_leftSideContainer->show();
    }
    if(m_sftpDock) {
        m_sftpDock->setWidget(m_rightSideContainer);
        m_rightSideContainer->show();
    }
    syncOtherSidePanelHints();
    updateSidebarChromeLabels();
    updateSftpPanelActiveState();
}

void QWoMainWindow::onSidePanelToggleRequested(bool isRight, const QString &id, bool checked)
{
    if(m_leftSideContainer == nullptr || m_rightSideContainer == nullptr) {
        return;
    }
    QWoSideDockContainer *target = isRight ? m_rightSideContainer.data() : m_leftSideContainer.data();
    QWoSideDockContainer *other = isRight ? m_leftSideContainer.data() : m_rightSideContainer.data();

    if(checked) {
        if(other->hasPanel(id)) {
            other->takePanel(id, this);
        }
        QString title, iconPath;
        if(sidePanelMeta(id, title, iconPath)) {
            if(QWidget *w = sidePanelWidget(id)) {
                target->addPanel(id, title, iconPath, w);
            }
        }
    }else{
        target->takePanel(id, this);
    }

    saveSidebarLayout();
    updateSftpPanelActiveState();
}

void QWoMainWindow::onSidePanelMoveOppositeRequested(bool fromRight, const QString &id)
{
    if(id.isEmpty()) {
        return;
    }
    onSidePanelToggleRequested(!fromRight, id, true);
    QDockWidget *destDock = fromRight ? m_sessionDock.data() : m_sftpDock.data();
    if(destDock) {
        destDock->setVisible(true);
        if(destDock->width() < 220) {
            resizeDocks(QList<QDockWidget*>() << destDock, QList<int>() << 300, Qt::Horizontal);
        }
    }
    updateSftpPanelActiveState();
}

void QWoMainWindow::onSwapSidebarsRequested()
{
    if(m_leftSideContainer == nullptr || m_rightSideContainer == nullptr) {
        return;
    }
    QStringList leftIds = m_leftSideContainer->panelIds();
    QStringList rightIds = m_rightSideContainer->panelIds();
    QString leftCur = m_leftSideContainer->currentPanelId();
    QString rightCur = m_rightSideContainer->currentPanelId();

    {
        const QSignalBlocker leftBlocker(m_leftSideContainer);
        const QSignalBlocker rightBlocker(m_rightSideContainer);
        m_leftSideContainer->takeAllPanels(this);
        m_rightSideContainer->takeAllPanels(this);

        auto addByIds = [this](QWoSideDockContainer *dst, const QStringList &ids) {
            for(const QString &id : ids) {
                QString title, iconPath;
                if(sidePanelMeta(id, title, iconPath)) {
                    if(QWidget *w = sidePanelWidget(id)) {
                        dst->addPanel(id, title, iconPath, w);
                    }
                }
            }
        };

        addByIds(m_leftSideContainer, rightIds);
        addByIds(m_rightSideContainer, leftIds);
        if(!rightCur.isEmpty()) {
            m_leftSideContainer->setCurrentPanel(rightCur);
        }
        if(!leftCur.isEmpty()) {
            m_rightSideContainer->setCurrentPanel(leftCur);
        }
    }

    saveSidebarLayout();
    updateSftpPanelActiveState();
}

void QWoMainWindow::onSidePanelCurrentChanged(bool isRight, const QString &id)
{
    Q_UNUSED(isRight);
    Q_UNUSED(id);
    saveSidebarLayout();
    updateSftpPanelActiveState();
}

void QWoMainWindow::applyCustomShortcuts()
{
    auto fmtLabel = [](const QString &base, const QKeySequence &seq) -> QString {
        QString s = seq.toString(QKeySequence::NativeText);
        return s.isEmpty() ? base : QString("%1 (%2)").arg(base, s);
    };
    // Clear QAction built-in shortcuts that are now dispatched uniformly by eventFilter
    if(ui->actionQuickConnect) {
        ui->actionQuickConnect->setShortcut(QKeySequence());
        ui->actionQuickConnect->setText(fmtLabel(tr("Quick Connect..."), QWoSetting::customShortcut("quickConnect")));
    }
    if(ui->actionSessionManagerTab) {
        ui->actionSessionManagerTab->setShortcut(QKeySequence());
        ui->actionSessionManagerTab->setText(fmtLabel(tr("Session Manager Tab"), QWoSetting::customShortcut("sessionManager")));
    }
    if(ui->actionSessionNew) {
        ui->actionSessionNew->setShortcut(QKeySequence());
        ui->actionSessionNew->setText(fmtLabel(tr("New"), QWoSetting::customShortcut("newSession")));
    }
    if(ui->actionOpenLocal) {
        ui->actionOpenLocal->setShortcut(QKeySequence());
        ui->actionOpenLocal->setText(fmtLabel(tr("Open local session"), QWoSetting::customShortcut("localShell")));
    }
    if(ui->actionOpenRemote) {
        ui->actionOpenRemote->setShortcut(QKeySequence());
    }
    if(ui->actionSelectAll) {
        ui->actionSelectAll->setText(fmtLabel(tr("Select All"), QWoSetting::customShortcut("selectAll")));
    }
    if(m_actCopyAll) {
        m_actCopyAll->setText(fmtLabel(tr("Copy All Session Content"), QWoSetting::customShortcut("copyAll")));
    }
    if(m_actLogSession) {
        m_actLogSession->setText(fmtLabel(tr("Log Session (From Now)"), QWoSetting::customShortcut("logSession")));
    }
    if(ui->actionTabClose) {
        ui->actionTabClose->setText(fmtLabel(tr("Close Current Tab"), QWoSetting::customShortcut("closeTab")));
    }
    if(m_actDuplicateTab) {
        m_actDuplicateTab->setText(fmtLabel(tr("Duplicate Tab"), QWoSetting::customShortcut("duplicateTab")));
    }
    if(m_actSessionOptions) {
        m_actSessionOptions->setText(fmtLabel(tr("Session Options..."), QWoSetting::customShortcut("sessionOptions")));
    }
    if(m_actNextTab) {
        m_actNextTab->setText(fmtLabel(tr("Next Tab"), QWoSetting::customShortcut("nextTab")));
    }
    if(m_actPrevTab) {
        m_actPrevTab->setText(fmtLabel(tr("Previous Tab"), QWoSetting::customShortcut("prevTab")));
    }
    if(m_actZoomIn) {
        m_actZoomIn->setText(fmtLabel(tr("Zoom In"), QWoSetting::customShortcut("zoomIn")));
    }
    if(m_actZoomOut) {
        m_actZoomOut->setText(fmtLabel(tr("Zoom Out"), QWoSetting::customShortcut("zoomOut")));
    }
    if(m_actZoomReset) {
        m_actZoomReset->setText(fmtLabel(tr("Reset Zoom"), QWoSetting::customShortcut("zoomReset")));
    }
    if(m_actFullScreen) {
        m_actFullScreen->setText(fmtLabel(tr("Full Screen"), QWoSetting::customShortcut("fullScreen")));
    }
    if(ui->actionFind) {
        ui->actionFind->setShortcut(QKeySequence());
        ui->actionFind->setText(fmtLabel(tr("Find..."), QWoSetting::customShortcut("findInTerm")));
    }
    if(ui->actionClearAll) {
        ui->actionClearAll->setText(fmtLabel(tr("Clear All"), QWoSetting::customShortcut("clearAll")));
    }
    if(ui->actionClearScreen) {
        ui->actionClearScreen->setText(fmtLabel(tr("Clear Screen"), QWoSetting::customShortcut("clearScreen")));
    }
    if(ui->actionClearHistory) {
        ui->actionClearHistory->setText(fmtLabel(tr("Clear History"), QWoSetting::customShortcut("clearHistory")));
    }
    if(ui->actionResetWindowSize) {
        ui->actionResetWindowSize->setText(fmtLabel(tr("Reset Window Size"), QWoSetting::customShortcut("resetTermSize")));
    }
    if(ui->actionReconnectSession) {
        ui->actionReconnectSession->setText(fmtLabel(tr("Reconnect Session"), QWoSetting::customShortcut("reconnectSession")));
    }
    if(ui->actionStopSession) {
        ui->actionStopSession->setText(fmtLabel(tr("Stop Session"), QWoSetting::customShortcut("disconnectSession")));
    }
    if(m_actCmdInput) {
        m_actCmdInput->setText(fmtLabel(tr("Command Input Window"), QWoSetting::customShortcut("toggleCmdInput")));
    }
    if(m_actQuickCmdBar) {
        m_actQuickCmdBar->setText(fmtLabel(tr("Quick Command Bar"), QWoSetting::customShortcut("toggleQuickCmdBar")));
    }
    if(m_actSftpDock) {
        m_actSftpDock->setText(fmtLabel(tr("Right Sidebar"), QWoSetting::customShortcut("toggleRightSidebar")));
    }
}

bool QWoMainWindow::isPointOnTabCloseButton(int idx, const QPoint &pos) const
{
    if(m_tab == nullptr || idx < 0 || idx >= m_tab->count()) {
        return false;
    }
    if(QWidget *btnR = m_tab->tabButton(idx, QTabBar::RightSide)) {
        if(btnR->isVisible() && btnR->geometry().contains(pos)) {
            return true;
        }
    }
    if(QWidget *btnL = m_tab->tabButton(idx, QTabBar::LeftSide)) {
        if(btnL->isVisible() && btnL->geometry().contains(pos)) {
            return true;
        }
    }
    return false;
}

void QWoMainWindow::cancelTabHoverSwitch()
{
    if(m_tabHoverTimer && m_tabHoverTimer->isActive()) {
        m_tabHoverTimer->stop();
    }
    m_tabHoverPendingIdx = -1;
}

bool QWoMainWindow::eventFilter(QObject *obj, QEvent *ev)
{
    QEvent::Type type = ev->type();
    if(obj == m_tab && m_tab != nullptr) {
        if(type == QEvent::MouseMove) {
            if(m_tabHoverSwitchDelayMs <= 0
               || QApplication::mouseButtons() != Qt::NoButton
               || QApplication::activeModalWidget() != nullptr
               || QApplication::activePopupWidget() != nullptr) {
                cancelTabHoverSwitch();
            }else{
                QMouseEvent *me = static_cast<QMouseEvent*>(ev);
                QPoint pos = me->pos();
                int idx = m_tab->tabAt(pos);
                if(idx < 0 || idx == m_tab->currentIndex() || isPointOnTabCloseButton(idx, pos)) {
                    cancelTabHoverSwitch();
                }else if(idx != m_tabHoverPendingIdx) {
                    m_tabHoverPendingIdx = idx;
                    if(m_tabHoverTimer) {
                        m_tabHoverTimer->start(m_tabHoverSwitchDelayMs);
                    }
                }
            }
        }else if(type == QEvent::Leave || type == QEvent::MouseButtonPress || type == QEvent::Wheel) {
            cancelTabHoverSwitch();
        }
    }
    if((type == QEvent::ShortcutOverride || type == QEvent::KeyPress) && obj && obj->isWidgetType()) {
        if(QApplication::activeWindow() == this
           && QApplication::activeModalWidget() == nullptr
           && QApplication::activePopupWidget() == nullptr) {
            QKeyEvent *ke = static_cast<QKeyEvent*>(ev);
            Qt::KeyboardModifiers mods = ke->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier | Qt::AltModifier | Qt::MetaModifier);
            int key = ke->key();

            QWidget *fw = QApplication::focusWidget();
            bool inTextInput = (fw != nullptr) && (fw->inherits("QLineEdit") || fw->inherits("QTextEdit")
                                || fw->inherits("QPlainTextEdit") || fw->inherits("QKeySequenceEdit"));

            auto dispatch = [&](auto fn, bool allowRepeat) -> bool {
                if(type == QEvent::ShortcutOverride) {
                    ke->accept();
                    return true;
                }
                ke->accept();
                if(allowRepeat || !ke->isAutoRepeat()) {
                    fn();
                }
                return true;
            };

            // Switch to Right (Next) Tab: customizable (default Ctrl+Tab) + Ctrl+PageDown
            if(QWoSetting::matchesKeyEvent(key, mods, QWoSetting::customShortcut("nextTab"))
               || (mods == Qt::ControlModifier && key == Qt::Key_PageDown)) {
                return dispatch([this]() { onSwitchToNextTab(); }, true);
            }
            // Switch to Left (Previous) Tab: customizable (default Ctrl+Shift+Tab) + Ctrl+PageUp
            if(QWoSetting::matchesKeyEvent(key, mods, QWoSetting::customShortcut("prevTab"))
               || (mods == Qt::ControlModifier && key == Qt::Key_PageUp)) {
                return dispatch([this]() { onSwitchToPrevTab(); }, true);
            }
            // Duplicate Current Tab: customizable (default Ctrl+Shift+D)
            if(QWoSetting::matchesKeyEvent(key, mods, QWoSetting::customShortcut("duplicateTab"))) {
                return dispatch([this]() { onDuplicateCurrentTab(); }, false);
            }
            // Close Current Tab: customizable (default Ctrl+Shift+W) + Ctrl+F4
            if(QWoSetting::matchesKeyEvent(key, mods, QWoSetting::customShortcut("closeTab"))
               || (mods == Qt::ControlModifier && key == Qt::Key_F4)) {
                return dispatch([this]() { onActionTabCloseTriggered(); }, false);
            }
            // Session Options: customizable (default Alt+O)
            if(QWoSetting::matchesKeyEvent(key, mods, QWoSetting::customShortcut("sessionOptions"))) {
                return dispatch([this]() { onSessionOptions(); }, false);
            }
            // Session Manager Tab: customizable (default Alt+S)
            if(QWoSetting::matchesKeyEvent(key, mods, QWoSetting::customShortcut("sessionManager"))) {
                return dispatch([this]() { onActionSessionManagerTabTriggered(); }, false);
            }
            // Quick Connect: customizable (default Alt+Q)
            if(QWoSetting::matchesKeyEvent(key, mods, QWoSetting::customShortcut("quickConnect"))) {
                return dispatch([this]() { onActionQuickConnectTriggered(); }, false);
            }
            // New Session: customizable (default Alt+N)
            if(QWoSetting::matchesKeyEvent(key, mods, QWoSetting::customShortcut("newSession"))) {
                return dispatch([this]() { onActionNewTriggered(); }, false);
            }
            // Open Default Local Shell: customizable (default Alt+L)
            if(QWoSetting::matchesKeyEvent(key, mods, QWoSetting::customShortcut("localShell"))) {
                return dispatch([this]() { onActionOpenLocalTriggered(); }, false);
            }
            // Log Session (From Now): customizable
            if(QWoSetting::matchesKeyEvent(key, mods, QWoSetting::customShortcut("logSession"))) {
                if(activeTermWidget() != nullptr) {
                    return dispatch([this]() { onToggleLogSession(); }, false);
                }
            }
            // Select All Session Content: customizable (default Ctrl+Shift+A)
            if(!inTextInput && QWoSetting::matchesKeyEvent(key, mods, QWoSetting::customShortcut("selectAll"))) {
                if(activeTermWidget() != nullptr) {
                    return dispatch([this]() { onActionSelectAllTriggered(); }, false);
                }
            }
            // Copy All Session Content: customizable
            if(!inTextInput && QWoSetting::matchesKeyEvent(key, mods, QWoSetting::customShortcut("copyAll"))) {
                if(activeTermWidget() != nullptr) {
                    return dispatch([this]() { onActionCopyAllTriggered(); }, false);
                }
            }
            // Find in Terminal: customizable (default Ctrl+Shift+F)
            if(!inTextInput && QWoSetting::matchesKeyEvent(key, mods, QWoSetting::customShortcut("findInTerm"))) {
                if(activeTermWidget() != nullptr) {
                    return dispatch([this]() { onActionFindTriggered(); }, false);
                }
            }
            // Clear Screen & Scrollback: customizable (default Ctrl+Shift+K)
            if(!inTextInput && QWoSetting::matchesKeyEvent(key, mods, QWoSetting::customShortcut("clearAll"))) {
                if(activeTermWidget() != nullptr) {
                    return dispatch([this]() { onActionClearAllTriggered(); }, false);
                }
            }
            // Clear Screen Only: customizable
            if(!inTextInput && QWoSetting::matchesKeyEvent(key, mods, QWoSetting::customShortcut("clearScreen"))) {
                if(activeTermWidget() != nullptr) {
                    return dispatch([this]() { onActionClearScreenTriggered(); }, false);
                }
            }
            // Clear Scrollback History: customizable
            if(!inTextInput && QWoSetting::matchesKeyEvent(key, mods, QWoSetting::customShortcut("clearHistory"))) {
                if(activeTermWidget() != nullptr) {
                    return dispatch([this]() { onActionClearHistoryTriggered(); }, false);
                }
            }
            // Reset Terminal Size: customizable
            if(!inTextInput && QWoSetting::matchesKeyEvent(key, mods, QWoSetting::customShortcut("resetTermSize"))) {
                if(activeTermWidget() != nullptr) {
                    return dispatch([this]() { onActionResetWindowSizeTriggered(); }, false);
                }
            }
            // Reconnect Current Session: customizable (default Alt+R)
            if(QWoSetting::matchesKeyEvent(key, mods, QWoSetting::customShortcut("reconnectSession"))) {
                if(activeShowerWidget() != nullptr) {
                    return dispatch([this]() { onActionReconnectSessionTriggered(); }, false);
                }
            }
            // Disconnect Current Session: customizable
            if(QWoSetting::matchesKeyEvent(key, mods, QWoSetting::customShortcut("disconnectSession"))) {
                if(activeShowerWidget() != nullptr) {
                    return dispatch([this]() { onActionStopSessionTriggered(); }, false);
                }
            }
            // Open SFTP for Current Session: customizable (default Alt+P)
            if(!inTextInput && QWoSetting::matchesKeyEvent(key, mods, QWoSetting::customShortcut("openSftp"))) {
                if(auto *tw = qobject_cast<QWoSshTermWidget*>(activeTermWidget())) {
                    if(!tw->target().isEmpty()) {
                        return dispatch([this, tw]() { onOpenSftpTabRequested(tw->target(), tw->gid()); }, false);
                    }
                }
            }
            // Split Pane Vertically: customizable
            if(!inTextInput && QWoSetting::matchesKeyEvent(key, mods, QWoSetting::customShortcut("splitVertical"))) {
                if(QWoTermWidget *tw = activeTermWidget()) {
                    return dispatch([tw]() { tw->splitWidget(tw->target(), tw->gid(), true); }, false);
                }
            }
            // Split Pane Horizontally: customizable
            if(!inTextInput && QWoSetting::matchesKeyEvent(key, mods, QWoSetting::customShortcut("splitHorizontal"))) {
                if(QWoTermWidget *tw = activeTermWidget()) {
                    return dispatch([tw]() { tw->splitWidget(tw->target(), tw->gid(), false); }, false);
                }
            }
            // Toggle Command Input Window: customizable (default Ctrl+Shift+I)
            if(QWoSetting::matchesKeyEvent(key, mods, QWoSetting::customShortcut("toggleCmdInput"))) {
                if(m_cmdInputWidget != nullptr) {
                    return dispatch([this]() { onToggleCommandInput(!m_cmdInputWidget->isVisible()); }, false);
                }
            }
            // Toggle Quick Command Bar: customizable
            if(QWoSetting::matchesKeyEvent(key, mods, QWoSetting::customShortcut("toggleQuickCmdBar"))) {
                if(m_quickCmdBar != nullptr) {
                    return dispatch([this]() { onToggleQuickCommandBar(!m_quickCmdBar->isVisible()); }, false);
                }
            }
            // Toggle Left Sidebar: customizable
            if(QWoSetting::matchesKeyEvent(key, mods, QWoSetting::customShortcut("toggleLeftSidebar"))) {
                if(m_sessionDock != nullptr) {
                    return dispatch([this]() { m_sessionDock->setVisible(!m_sessionDock->isVisible()); }, false);
                }
            }
            // Toggle Right Sidebar (SFTP): customizable
            if(QWoSetting::matchesKeyEvent(key, mods, QWoSetting::customShortcut("toggleRightSidebar"))) {
                if(m_sftpDock != nullptr) {
                    return dispatch([this]() { onToggleSftpDock(); }, false);
                }
            }
            // Zoom In Terminal: customizable (default Ctrl+=) + Ctrl++
            if(!inTextInput && (QWoSetting::matchesKeyEvent(key, mods, QWoSetting::customShortcut("zoomIn"))
               || (mods == Qt::ControlModifier && key == Qt::Key_Plus)
               || (mods == (Qt::ControlModifier | Qt::ShiftModifier) && key == Qt::Key_Plus))) {
                if(activeTermWidget() != nullptr) {
                    return dispatch([this]() { onZoomIn(); }, true);
                }
            }
            // Zoom Out Terminal: customizable (default Ctrl+-)
            if(!inTextInput && QWoSetting::matchesKeyEvent(key, mods, QWoSetting::customShortcut("zoomOut"))) {
                if(activeTermWidget() != nullptr) {
                    return dispatch([this]() { onZoomOut(); }, true);
                }
            }
            // Reset Terminal Zoom: customizable (default Ctrl+0)
            if(!inTextInput && QWoSetting::matchesKeyEvent(key, mods, QWoSetting::customShortcut("zoomReset"))) {
                if(activeTermWidget() != nullptr) {
                    return dispatch([this]() { onZoomReset(); }, false);
                }
            }
            // Full Screen toggle: customizable (default F11)
            if(QWoSetting::matchesKeyEvent(key, mods, QWoSetting::customShortcut("fullScreen"))) {
                return dispatch([this]() { onToggleFullScreen(); }, false);
            }
            // Direct Tab Switch: Alt+1..8 / Ctrl+1..8 -> Tab 1..8; Alt+9 / Ctrl+9 -> Last Tab
            if((mods == Qt::AltModifier || mods == Qt::ControlModifier) && key >= Qt::Key_1 && key <= Qt::Key_9) {
                int idx = (key == Qt::Key_9) ? -1 : (key - Qt::Key_1);
                return dispatch([this, idx]() { onSwitchToTabIndex(idx); }, false);
            }
        }
    }
    return QMainWindow::eventFilter(obj, ev);
}

void QWoMainWindow::initStatusBar()
{
    QStatusBar *bar = ui->statusBar;
    if(bar == nullptr) {
        bar = new QStatusBar(this);
        setStatusBar(bar);
    }
    bar->setObjectName("windStatusBar");
    bar->setSizeGripEnabled(true);
    bar->setFixedHeight(28);
    bar->setContextMenuPolicy(Qt::CustomContextMenu);
    QObject::connect(bar, &QWidget::customContextMenuRequested, this, [=](const QPoint& pos) {
        QMenu menu(this);
        populateBottomQuickMenu(&menu);
        menu.exec(bar->mapToGlobal(pos));
    });

    auto makeStatusBtn = [&](const QString& iconPath, const QString& text, const QString& tip, bool checkable = false) -> QToolButton* {
        QToolButton *b = new QToolButton(bar);
        b->setObjectName("statusBarBtn");
        b->setToolButtonStyle(text.isEmpty() ? Qt::ToolButtonIconOnly : Qt::ToolButtonTextBesideIcon);
        if(!iconPath.isEmpty()) {
            b->setIcon(QIcon(iconPath));
            b->setIconSize(QSize(14, 14));
        }
        b->setText(text);
        b->setToolTip(tip);
        b->setCheckable(checkable);
        b->setFixedHeight(24);
        return b;
    };

    m_statusQuickButtons.clear();

    // Bottom-left panel toggles: Left Sidebar & Quick Command Bar (managed uniformly)
    m_btnStatusDock = makeStatusBtn("../private/skins/black/layout.png", tr("Left"), tr("Toggle Left Sidebar"), true);
    m_btnStatusDock->setChecked(true);
    QObject::connect(m_btnStatusDock, SIGNAL(clicked()), this, SLOT(onLayout()));
    bar->addWidget(m_btnStatusDock);
    m_statusQuickButtons["leftDock"].append(m_btnStatusDock);

    m_btnStatusQuickCmds = makeStatusBtn("../private/skins/black/enter.png", tr("Quick Cmds"), tr("Show / Hide Bottom Quick Command Bar"), true);
    m_btnStatusQuickCmds->setChecked(QWoSetting::value("quickCommandBar/visible", true).toBool());
    QObject::connect(m_btnStatusQuickCmds, SIGNAL(toggled(bool)), this, SLOT(onToggleQuickCommandBar(bool)));
    bar->addWidget(m_btnStatusQuickCmds);
    m_statusQuickButtons["quickCmds"].append(m_btnStatusQuickCmds);

    m_btnStatusCmdInput = makeStatusBtn("../private/skins/black/console.png", tr("Cmd Input"), tr("Show / Hide Command Input Window"), true);
    m_btnStatusCmdInput->setChecked(QWoSetting::value("commandInput/visible", false).toBool());
    QObject::connect(m_btnStatusCmdInput, SIGNAL(toggled(bool)), this, SLOT(onToggleCommandInput(bool)));
    bar->addWidget(m_btnStatusCmdInput);
    m_statusQuickButtons["cmdInput"].append(m_btnStatusCmdInput);

    m_btnStatusLogging = makeStatusBtn(QString(), tr("● LOG"), tr("Session is logging to file (click for options)"));
    m_btnStatusLogging->setObjectName(QStringLiteral("statusBarLogBtn"));
    m_btnStatusLogging->setVisible(false);
    m_btnStatusLogging->setPopupMode(QToolButton::InstantPopup);
    QMenu *logStatusMenu = new QMenu(m_btnStatusLogging);
    QObject::connect(logStatusMenu, &QMenu::aboutToShow, this, [=]() {
        logStatusMenu->clear();
        QWoTermWidget *tw = activeTermWidget();
        if(tw && tw->hasHistoryFile()) {
            QString fp = tw->historyFilePath();
            QAction *infoAct = logStatusMenu->addAction(QFileInfo(fp).fileName());
            infoAct->setEnabled(false);
            logStatusMenu->addSeparator();
            logStatusMenu->addAction(tr("Stop Logging"), this, SLOT(onActionStopLogFileTriggered()));
            logStatusMenu->addAction(tr("Open Log File"), this, SLOT(onActionOpenLogFileTriggered()));
            logStatusMenu->addAction(tr("Open Log Directory"), this, SLOT(onActionOpenLogDirectoryTriggered()));
        }
    });
    m_btnStatusLogging->setMenu(logStatusMenu);
    bar->addWidget(m_btnStatusLogging);

    m_btnStopQuickSeq = makeStatusBtn("../private/skins/black/tabclose.png", tr("Stop Delay"), tr("Cancel running delayed quick command"));
    m_btnStopQuickSeq->setVisible(false);
    QObject::connect(m_btnStopQuickSeq, SIGNAL(clicked()), this, SLOT(onCancelQuickCommandSequence()));
    bar->addWidget(m_btnStopQuickSeq);

    m_lblStatusTab = new QLabel(tr("Ready"), bar);
    m_lblStatusTab->setObjectName("statusBarInfo");
    m_lblStatusTab->setMinimumWidth(0);
    m_lblStatusTab->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    bar->addWidget(m_lblStatusTab, 1);

    // Optional right-side quick buttons (all customizable via Quick Bar menu)
    auto addPermQuick = [&](const QString& key, const QString& iconPath, const QString& text, const QString& tip, const char *slotName) -> QToolButton* {
        QToolButton *b = makeStatusBtn(iconPath, text, tip);
        QObject::connect(b, SIGNAL(clicked()), this, slotName);
        bar->addPermanentWidget(b);
        m_statusQuickButtons[key].append(b);
        return b;
    };

    addPermQuick("sessions", "../private/skins/black/manage.png", tr("Sessions"), tr("Session Manager Tab (Alt+S)"), SLOT(onOpenSessionManagerTab()));
    addPermQuick("quick", "../private/skins/black/connect.png", tr("Quick Connect"), tr("Quick Connect (Alt+Q)"), SLOT(onQuickConnect()));
    addPermQuick("local", "../private/skins/black/console.png", tr("Local Shell"), tr("Open Local Shell (Alt+L)"), SLOT(onOpenLocalSession()));
    addPermQuick("serial", "../private/skins/black/serialport.png", tr("SerialPort"), tr("Open SerialPort"), SLOT(onOpenSerialPort()));
    addPermQuick("new", "../private/skins/black/add2.png", tr("New"), tr("New Session (Alt+N)"), SLOT(onNewSession()));
    addPermQuick("keys", "../private/skins/black/keyset.png", tr("SSH Keys"), tr("SSH Identity Key Manager"), SLOT(onActionSshKeyManageTriggered()));
    addPermQuick("tunnel", "../private/skins/black/magento.png", tr("Tunnel"), tr("SSH Tunnel / Port Forwarding"), SLOT(onTunnelButtonClicked()));
    addPermQuick("merge", "../private/skins/black/merge.png", tr("Merge"), tr("Merge Right Tab into Split Pane"), SLOT(onTabMergeButtonClicked()));
    addPermQuick("separate", "../private/skins/black/seperate.png", tr("Separate"), tr("Restore Merged Split Panes to Separate Tabs"), SLOT(onTabSeperateButtonClicked()));
    addPermQuick("playbooks", "../private/skins/black/js.png", tr("Playbooks"), tr("Open Playbooks"), SLOT(onPlaybookButtonClicked()));

    // Optional Prev / Next Tab quick buttons
    QToolButton *btnPrevTab = makeStatusBtn("../private/skins/black/up.png", tr("Prev"), tr("Previous Tab (Ctrl+Shift+Tab)"));
    QObject::connect(btnPrevTab, SIGNAL(clicked()), this, SLOT(onSwitchToPrevTab()));
    bar->addPermanentWidget(btnPrevTab);
    m_statusQuickButtons["tabnav"].append(btnPrevTab);

    QToolButton *btnNextTab = makeStatusBtn("../private/skins/black/down.png", tr("Next"), tr("Next Tab (Ctrl+Tab)"));
    QObject::connect(btnNextTab, SIGNAL(clicked()), this, SLOT(onSwitchToNextTab()));
    bar->addPermanentWidget(btnNextTab);
    m_statusQuickButtons["tabnav"].append(btnNextTab);

    // Terminal Character Encoding quick switcher (aligned with SecureCRT)
    m_btnStatusEncoding = makeStatusBtn(QString(), QStringLiteral("UTF-8"), tr("Character Encoding (click to switch)"));
    m_btnStatusEncoding->setPopupMode(QToolButton::InstantPopup);
    m_btnStatusEncoding->setVisible(false);
    QMenu *encMenu = new QMenu(m_btnStatusEncoding);
    QObject::connect(encMenu, &QMenu::aboutToShow, this, [=]() {
        populateEncodingMenu(encMenu);
    });
    m_btnStatusEncoding->setMenu(encMenu);
    bar->addPermanentWidget(m_btnStatusEncoding);

    // Terminal Font quick switcher (aligned with SecureCRT)
    m_btnStatusFont = makeStatusBtn(QString(), QStringLiteral("Font"), tr("Terminal Font (click to change)"));
    m_btnStatusFont->setPopupMode(QToolButton::InstantPopup);
    m_btnStatusFont->setVisible(false);
    QMenu *fontMenu = new QMenu(m_btnStatusFont);
    QObject::connect(fontMenu, &QMenu::aboutToShow, this, [=]() {
        populateFontMenu(fontMenu);
    });
    m_btnStatusFont->setMenu(fontMenu);
    bar->addPermanentWidget(m_btnStatusFont);

    // Terminal zoom indicator & quick zoom menu
    m_btnStatusZoom = makeStatusBtn(QString(), QStringLiteral("100%"), tr("Terminal Zoom (Ctrl+Mouse Wheel / Ctrl+= / Ctrl+- / Ctrl+0)"));
    m_btnStatusZoom->setPopupMode(QToolButton::InstantPopup);
    m_btnStatusZoom->setVisible(false);
    QMenu *zoomMenu = new QMenu(m_btnStatusZoom);
    zoomMenu->addAction(tr("Zoom In"), this, SLOT(onZoomIn()));
    zoomMenu->addAction(tr("Zoom Out"), this, SLOT(onZoomOut()));
    zoomMenu->addSeparator();
    zoomMenu->addAction(tr("Reset Zoom (100%)"), this, SLOT(onZoomReset()));
    m_btnStatusZoom->setMenu(zoomMenu);
    bar->addPermanentWidget(m_btnStatusZoom);

    m_lblStatusCount = new QLabel(bar);
    m_lblStatusCount->setObjectName("statusBarCount");
    bar->addPermanentWidget(m_lblStatusCount);

    // Customize Status Bar Buttons (icon-only gear button, avoids duplicate "Quick" label)
    m_btnStatusQuickConfig = makeStatusBtn("../private/skins/black/setting.png", QString(), tr("Customize Status Bar Buttons"));
    QObject::connect(m_btnStatusQuickConfig, &QToolButton::clicked, this, [=]() {
        QMenu menu(this);
        populateBottomQuickMenu(&menu);
        menu.adjustSize();
        QSize sz = menu.sizeHint();
        QPoint pos = m_btnStatusQuickConfig->mapToGlobal(QPoint(m_btnStatusQuickConfig->width() - sz.width(), -sz.height()));
        menu.exec(pos);
    });
    bar->addPermanentWidget(m_btnStatusQuickConfig);

    // Bottom-right panel toggle: Right Sidebar (sits directly under the Right Sidebar)
    m_btnStatusSftpDock = makeStatusBtn("../private/skins/black/layout.png", tr("Right"), tr("Toggle Right Sidebar"), true);
    m_btnStatusSftpDock->setChecked(false);
    QObject::connect(m_btnStatusSftpDock, SIGNAL(clicked()), this, SLOT(onToggleSftpDock()));
    bar->addPermanentWidget(m_btnStatusSftpDock);
    m_statusQuickButtons["rightDock"].append(m_btnStatusSftpDock);

    QObject::connect(QWoSshConf::instance(), &QWoSshConf::dataReset, this, [=]() {
        updateStatusBarInfo();
    });

    applyBottomQuickButtonsVisibility();
    updateStatusBarInfo();
}

void QWoMainWindow::populateEncodingMenu(QMenu *menu)
{
    if(menu == nullptr) {
        return;
    }
    menu->clear();
    QWoTermWidget *tw = activeTermWidget();
    if(tw == nullptr) {
        return;
    }
    QString current = tw->currentTextCodec().trimmed();
    if(current.isEmpty() || current.compare(QStringLiteral("UTF8"), Qt::CaseInsensitive) == 0) {
        current = QStringLiteral("UTF-8");
    }else if(current.compare(QStringLiteral("System"), Qt::CaseInsensitive) == 0
             || current.compare(QStringLiteral("Default"), Qt::CaseInsensitive) == 0) {
        current = QStringLiteral("ANSI");
    }
    QTextCodec *loc = QTextCodec::codecForLocale();
    QString localeName = loc ? QString::fromLatin1(loc->name()) : QStringLiteral("System");

    struct EncItem {
        QString id;
        QString label;
    };
    const QList<EncItem> items = {
        { QStringLiteral("UTF-8"),        QStringLiteral("UTF-8") },
        { QStringLiteral("ANSI"),         tr("ANSI / System Default (%1)").arg(localeName) },
        { QStringLiteral("GB18030"),      tr("GB18030 (Simplified Chinese)") },
        { QStringLiteral("GBK"),          tr("GBK (Simplified Chinese)") },
        { QStringLiteral("Big5"),         tr("Big5 (Traditional Chinese)") },
        { QStringLiteral("ISO-8859-1"),   tr("ISO-8859-1 (Western European / Latin-1)") },
        { QStringLiteral("Windows-1252"), tr("Windows-1252 (Western ANSI)") },
        { QStringLiteral("Shift-JIS"),    tr("Shift-JIS (Japanese)") },
        { QStringLiteral("EUC-JP"),       tr("EUC-JP (Japanese)") },
        { QStringLiteral("EUC-KR"),       tr("EUC-KR (Korean)") },
        { QStringLiteral("KOI8-R"),       tr("KOI8-R (Cyrillic)") },
        { QStringLiteral("Windows-1251"), tr("Windows-1251 (Cyrillic)") },
        { QStringLiteral("IBM850"),       tr("IBM850 (OEM Latin-1)") },
        { QStringLiteral("IBM437"),       tr("IBM437 (OEM US)") }
    };

    bool matched = false;
    for(const EncItem &it : items) {
        QAction *act = menu->addAction(it.label);
        act->setCheckable(true);
        bool isCur = (current.compare(it.id, Qt::CaseInsensitive) == 0);
        if(isCur) {
            matched = true;
        }
        act->setChecked(isCur);
        QString codecId = it.id;
        QObject::connect(act, &QAction::triggered, this, [=]() {
            QWoTermWidget *active = activeTermWidget();
            if(active) {
                active->applySessionCodec(codecId, true);
                updateStatusBarInfo();
                focusActiveTabContent();
            }
        });
    }
    if(!matched) {
        menu->addSeparator();
        QAction *actCur = menu->addAction(current);
        actCur->setCheckable(true);
        actCur->setChecked(true);
        actCur->setEnabled(false);
    }
    menu->addSeparator();
    menu->addAction(tr("More Encodings (Session Options)..."), this, SLOT(onSessionOptions()));
}

void QWoMainWindow::populateFontMenu(QMenu *menu)
{
    if(menu == nullptr) {
        return;
    }
    menu->clear();
    QWoTermWidget *tw = activeTermWidget();
    if(tw == nullptr) {
        return;
    }
    QFont cur = tw->currentTerminalFont();
    QString fam = cur.family();
    int curPt = cur.pointSize();

    menu->addAction(tr("Choose Font..."), this, SLOT(onChooseTerminalFont()));
    menu->addSeparator();

    const int sizes[] = { 9, 10, 11, 12, 14, 16, 18, 20, 24 };
    for(int sz : sizes) {
        QAction *act = menu->addAction(QStringLiteral("%1 pt").arg(sz));
        act->setCheckable(true);
        act->setChecked(curPt == sz);
        QObject::connect(act, &QAction::triggered, this, [=]() {
            QWoTermWidget *active = activeTermWidget();
            if(active) {
                active->applySessionFont(active->currentTerminalFont().family(), sz, true);
                updateStatusBarInfo();
                focusActiveTabContent();
            }
        });
    }
    menu->addSeparator();
    menu->addAction(tr("Appearance Options (Session Options)..."), this, SLOT(onSessionOptions()));
}

void QWoMainWindow::populateLocalShellMenu(QMenu *menu)
{
    if(!menu) {
        return;
    }
    menu->clear();
    QList<QWoUtils::LocalShellProfile> shells = QWoUtils::availableLocalShells(false);
    bool hasShell = false;
    bool hasWsl = false;
    for(const QWoUtils::LocalShellProfile &p : shells) {
        if(p.category == "shell") {
            hasShell = true;
            menu->addAction(QIcon("../private/skins/black/console.png"), p.name, this, [=]() {
                onOpenLocalShellProfile(p.command, p.name);
            });
        }
    }
    for(const QWoUtils::LocalShellProfile &p : shells) {
        if(p.category == "wsl") {
            if(!hasWsl && hasShell) {
                menu->addSeparator();
            }
            hasWsl = true;
            menu->addAction(QIcon("../private/skins/black/console.png"), p.name, this, [=]() {
                onOpenLocalShellProfile(p.command, p.name);
            });
        }
    }
    if(!hasShell && !hasWsl) {
        menu->addAction(QIcon("../private/skins/black/console.png"), tr("Default Local Shell"), this, SLOT(onOpenLocalSession()));
    }
    menu->addSeparator();
    menu->addAction(QIcon("../private/skins/black/reload.png"), tr("Refresh Local Shells / WSL"), this, [=]() {
        QWoUtils::availableLocalShells(true);
    });
}

QStringList QWoMainWindow::normalizedStatusBarQuickKeys() const
{
    const QStringList defaultKeys = defaultStatusQuickButtonKeys();
    int schemaVer = QWoSetting::value("statusBar/quickButtonsVersion", 0).toInt();
    if(schemaVer >= kStatusQuickButtonsSchemaVersion) {
        return QWoSetting::value("statusBar/quickButtons", defaultKeys).toStringList();
    }

    bool legacyInit = QWoSetting::value("statusBar/quickButtonsInitialized", false).toBool();
    if(!legacyInit) {
        return defaultKeys;
    }

    const QStringList validKeys = allStatusQuickButtonKeys();
    const QStringList legacy = QWoSetting::value("statusBar/quickButtons", QStringList()).toStringList();
    QStringList migrated;
    for(int i = 0; i < legacy.size(); ++i) {
        QString k = legacy.at(i);
        if(k == QLatin1String("dock")) {
            k = QStringLiteral("leftDock");
        }
        if(validKeys.contains(k) && !migrated.contains(k)) {
            migrated.append(k);
        }
    }
    // Previously Right Sidebar & Quick Command Bar were always pinned; keep them visible on upgrade.
    if(!migrated.contains(QStringLiteral("rightDock"))) {
        migrated.append(QStringLiteral("rightDock"));
    }
    if(!migrated.contains(QStringLiteral("quickCmds"))) {
        migrated.append(QStringLiteral("quickCmds"));
    }
    if(!migrated.contains(QStringLiteral("cmdInput"))) {
        migrated.append(QStringLiteral("cmdInput"));
    }
    QWoSetting::setValue("statusBar/quickButtons", migrated);
    QWoSetting::setValue("statusBar/quickButtonsVersion", kStatusQuickButtonsSchemaVersion);
    return migrated;
}

void QWoMainWindow::populateBottomQuickMenu(QMenu *menu)
{
    if(menu == nullptr) {
        return;
    }
    menu->clear();

    const QStringList enabledKeys = normalizedStatusBarQuickKeys();
    bool showAllGroup = QWoSetting::value("statusBar/showQuickBar", true).toBool();

    QAction *actMaster = menu->addAction(tr("Show Status Bar Buttons"));
    actMaster->setCheckable(true);
    actMaster->setChecked(showAllGroup);
    QObject::connect(actMaster, &QAction::triggered, this, [=](bool checked) {
        QWoSetting::setValue("statusBar/showQuickBar", checked);
        applyBottomQuickButtonsVisibility();
    });

    auto addGroup = [&](const QString &headerText, bool panelGroup) {
        menu->addSeparator();
        QAction *hdr = menu->addAction(headerText);
        hdr->setEnabled(false);

        for(int i = 0; i < kStatusQuickButtonCount; ++i) {
            if(kStatusQuickButtonDefs[i].isPanelToggle != panelGroup) {
                continue;
            }
            const QString key = QString::fromLatin1(kStatusQuickButtonDefs[i].key);
            QAction *act = menu->addAction(QIcon(kStatusQuickButtonDefs[i].icon), tr(kStatusQuickButtonDefs[i].label));
            act->setCheckable(true);
            act->setChecked(enabledKeys.contains(key));
            act->setEnabled(showAllGroup);
            QObject::connect(act, &QAction::triggered, this, [=](bool checked) {
                QStringList cur = normalizedStatusBarQuickKeys();
                if(checked) {
                    if(!cur.contains(key)) {
                        cur.append(key);
                    }
                }else{
                    cur.removeAll(key);
                }
                QWoSetting::setValue("statusBar/quickButtonsInitialized", true);
                QWoSetting::setValue("statusBar/quickButtonsVersion", kStatusQuickButtonsSchemaVersion);
                QWoSetting::setValue("statusBar/quickButtons", cur);
                applyBottomQuickButtonsVisibility();
            });
        }
    };

    addGroup(tr("Panel Toggles"), true);
    addGroup(tr("Quick Actions"), false);

    menu->addSeparator();
    menu->addAction(tr("Show All Buttons"), this, [=]() {
        QWoSetting::setValue("statusBar/showQuickBar", true);
        QWoSetting::setValue("statusBar/quickButtonsInitialized", true);
        QWoSetting::setValue("statusBar/quickButtonsVersion", kStatusQuickButtonsSchemaVersion);
        QWoSetting::setValue("statusBar/quickButtons", allStatusQuickButtonKeys());
        applyBottomQuickButtonsVisibility();
    });
    menu->addAction(tr("Panel Toggles Only"), this, [=]() {
        QWoSetting::setValue("statusBar/showQuickBar", true);
        QWoSetting::setValue("statusBar/quickButtonsInitialized", true);
        QWoSetting::setValue("statusBar/quickButtonsVersion", kStatusQuickButtonsSchemaVersion);
        QWoSetting::setValue("statusBar/quickButtons", panelToggleStatusQuickButtonKeys());
        applyBottomQuickButtonsVisibility();
    });
    menu->addAction(tr("Reset to Default"), this, [=]() {
        QWoSetting::setValue("statusBar/showQuickBar", true);
        QWoSetting::setValue("statusBar/quickButtonsInitialized", true);
        QWoSetting::setValue("statusBar/quickButtonsVersion", kStatusQuickButtonsSchemaVersion);
        QWoSetting::setValue("statusBar/quickButtons", defaultStatusQuickButtonKeys());
        applyBottomQuickButtonsVisibility();
    });
}

void QWoMainWindow::applyBottomQuickButtonsVisibility()
{
    bool showAllGroup = QWoSetting::value("statusBar/showQuickBar", true).toBool();
    const QStringList enabledKeys = normalizedStatusBarQuickKeys();

    for(auto it = m_statusQuickButtons.begin(); it != m_statusQuickButtons.end(); ++it) {
        bool vis = showAllGroup && enabledKeys.contains(it.key());
        const QList<QPointer<QToolButton>> &btns = it.value();
        for(int i = 0; i < btns.size(); ++i) {
            if(btns.at(i)) {
                btns.at(i)->setVisible(vis);
            }
        }
    }
}

void QWoMainWindow::refreshLoggingStatus()
{
    updateStatusBarInfo();
}

void QWoMainWindow::onActiveTermFocusChanged()
{
    syncSidebarSftpSession();
    syncQuickCommandBarSession();
    updateStatusBarInfo();
}

void QWoMainWindow::showTemporaryStatus(const QString &msg, int durationMs)
{
    if(m_lblStatusTab) {
        m_lblStatusTab->setText(QStringLiteral("  ") + msg);
        if(durationMs > 0) {
            QTimer::singleShot(durationMs, this, [this]() {
                updateStatusBarInfo();
            });
        }
    }
}

void QWoMainWindow::reloadQuickCommandBar(bool ensureVisible)
{
    if(m_quickCmdBar) {
        m_quickCmdBar->reload();
        if(ensureVisible && !m_quickCmdBar->isVisible()) {
            onToggleQuickCommandBar(true);
        }
    }
}

QString QWoMainWindow::resolveSshCurrentPath(const QString &target, int gid) const
{
    // 1. Prefer the currently active SSH tab if it matches this SFTP target/gid
    QWoShowerWidget *activeW = const_cast<QWoMainWindow*>(this)->activeShowerWidget();
    if(QWoSshTermWidgetImpl *activeSsh = qobject_cast<QWoSshTermWidgetImpl*>(activeW)) {
        if((gid > 0 && activeSsh->gid() == gid) || (!target.isEmpty() && activeSsh->targetName() == target)) {
            QString p = activeSsh->currentRemotePath(gid, target);
            if(!p.isEmpty()) {
                return p;
            }
        }
    }

    if(m_tab == nullptr) {
        return QString();
    }

    // 2. Scan all open tabs: pass 1 exact gid match, pass 2 target match
    for(int pass = 0; pass < 2; ++pass) {
        const bool matchByGid = (pass == 0);
        if(matchByGid && gid <= 0) {
            continue;
        }
        for(int i = 0; i < m_tab->count(); ++i) {
            QWoShowerWidget *impl = m_tab->tabData(i).value<QWoShowerWidget*>();
            QWoSshTermWidgetImpl *sshImpl = qobject_cast<QWoSshTermWidgetImpl*>(impl);
            if(sshImpl == nullptr) {
                continue;
            }
            bool matched = matchByGid
                ? (sshImpl->gid() == gid)
                : (!target.isEmpty() && sshImpl->targetName() == target);
            if(!matched) {
                continue;
            }
            QString p = sshImpl->currentRemotePath(matchByGid ? gid : -1, target);
            if(!p.isEmpty()) {
                return p;
            }
        }
    }
    return QString();
}

void QWoMainWindow::updateStatusBarInfo()
{
    QWoTermWidget *tw = activeTermWidget();
    QWoTermWidgetImpl *activeImpl = qobject_cast<QWoTermWidgetImpl*>(activeShowerWidget());
    const bool canSeparate = (activeImpl != nullptr && activeImpl->termCount() > 1);
    if(m_btnTabSeparate) {
        m_btnTabSeparate->setEnabled(canSeparate);
    }
    if(m_statusQuickButtons.contains(QStringLiteral("separate"))) {
        const QList<QPointer<QToolButton>> &sepBtns = m_statusQuickButtons[QStringLiteral("separate")];
        for(int i = 0; i < sepBtns.size(); ++i) {
            if(sepBtns.at(i)) {
                sepBtns.at(i)->setEnabled(canSeparate);
            }
        }
    }
    bool isLogging = (tw != nullptr && tw->hasHistoryFile());
    if(m_btnStatusLogging) {
        m_btnStatusLogging->setVisible(isLogging);
        if(isLogging) {
            QString fp = tw->historyFilePath();
            QString fn = QFileInfo(fp).fileName();
            m_btnStatusLogging->setText(QStringLiteral("● LOG: %1").arg(fn.isEmpty() ? tr("Active") : fn));
            m_btnStatusLogging->setToolTip(tr("Logging session from start point to:\n%1\nClick to stop or open log.").arg(fp));
        }
    }
    if(m_btnStatusEncoding) {
        m_btnStatusEncoding->setVisible(tw != nullptr);
        if(tw != nullptr) {
            QString enc = tw->currentTextCodec().trimmed();
            if(enc.isEmpty()) {
                enc = QStringLiteral("UTF-8");
            }
            m_btnStatusEncoding->setText(enc);
        }
    }
    if(m_btnStatusFont) {
        m_btnStatusFont->setVisible(tw != nullptr);
        if(tw != nullptr) {
            QFont ft = tw->currentTerminalFont();
            QString fam = ft.family();
            if(fam.length() > 16) {
                fam = fam.left(15) + QStringLiteral("…");
            }
            m_btnStatusFont->setText(QStringLiteral("%1 %2pt").arg(fam).arg(ft.pointSize()));
            m_btnStatusFont->setToolTip(tr("Terminal Font: %1, %2pt (click to change)").arg(ft.family()).arg(ft.pointSize()));
        }
    }
    if(m_btnStatusZoom) {
        m_btnStatusZoom->setVisible(tw != nullptr);
        if(tw != nullptr) {
            m_btnStatusZoom->setText(QStringLiteral("%1%").arg(tw->zoomPercent()));
        }
    }
    if(m_lblStatusTab) {
        int idx = m_tab ? m_tab->currentIndex() : -1;
        if(idx >= 0 && m_tab) {
            m_lblStatusTab->setText(QStringLiteral("  ") + m_tab->tabText(idx));
        }else{
            m_lblStatusTab->setText(QStringLiteral("  ") + tr("No active tab  •  Alt+S Sessions  |  Alt+Q Quick Connect"));
        }
    }
    if(m_lblStatusCount) {
        int active = m_shower ? m_shower->activeSessionTargets().size() : 0;
        int total = QWoSshConf::instance()->hostCount();
        m_lblStatusCount->setText(tr("Active: %1  |  Saved: %2  ").arg(active).arg(total));
    }
}

void QWoMainWindow::restoreLastState()
{
    initFlexibleSidebars();

    QByteArray geom = QWoSetting::value("mainwindow/geometry").toByteArray();
    if(!geom.isEmpty()) {
        restoreGeometry(geom);
    }else{
        resize(1280, 780);
    }

    QByteArray buf = QWoSetting::value("mainwindow/lastLayout").toByteArray();
    if(!buf.isEmpty()) {
        restoreState(buf);
    }else if(m_sessionDock) {
        m_sessionDock->setVisible(true);
        resizeDocks(QList<QDockWidget*>() << m_sessionDock, QList<int>() << 265, Qt::Horizontal);
    }

    m_sessionDock->setFloating(false);
    if(m_btnStatusDock) {
        m_btnStatusDock->setChecked(m_sessionDock->isVisible());
    }
    if(m_sftpDock) {
        m_sftpDock->setFloating(false);
        if(m_btnStatusSftpDock) {
            m_btnStatusSftpDock->setChecked(m_sftpDock->isVisible());
        }
    }
    if(ui->mainToolBar) {
        QVariant tbVis = QWoSetting::value("toolbar/visible");
        if(tbVis.isValid()) {
            ui->mainToolBar->setVisible(tbVis.toBool());
        }
        if(ui->actionToolBar) {
            ui->actionToolBar->setChecked(ui->mainToolBar->isVisible());
        }
    }
    if(ui->statusBar) {
        bool sbVis = QWoSetting::value("statusBar/visible", true).toBool();
        ui->statusBar->setVisible(sbVis);
        if(m_actStatusBar) {
            m_actStatusBar->setChecked(sbVis);
        }
    }
    if(ui->actionSessionList && m_sessionDock) {
        ui->actionSessionList->setChecked(m_sessionDock->isVisible());
    }
    updateSidebarChromeLabels();
    applyBottomQuickButtonsVisibility();
    m_perTabSidebarState = QWoSetting::perTabSidebarState();
    m_defaultLeftDockVisible = (m_sessionDock != nullptr && m_sessionDock->isVisible());
    m_defaultRightDockVisible = (m_sftpDock != nullptr && m_sftpDock->isVisible());
    if(QDockWidget *sftpDock = activeSftpDock()) {
        m_defaultSftpDockVisible = sftpDock->isVisible();
    }
    syncSidebarSftpSession();
    syncQuickCommandBarSession();
    updateSftpPanelActiveState();
    updateStatusBarInfo();

    if(m_cmdInputWidget && m_cmdInputWidget->isVisible() && m_centralSplitter) {
        QTimer::singleShot(0, this, [this]() {
            if(m_cmdInputWidget && m_cmdInputWidget->isVisible() && m_centralSplitter) {
                int savedH = qBound(68, QWoSetting::value("commandInput/height", 96).toInt(), 360);
                int totalH = m_centralSplitter->height();
                if(totalH > savedH + 120) {
                    m_centralSplitter->setSizes(QList<int>() << (totalH - savedH) << savedH);
                }
            }
        });
    }
}

void QWoMainWindow::saveLastState()
{
    if(m_cmdInputWidget && m_cmdInputWidget->isVisible()) {
        int h = m_cmdInputWidget->height();
        if(h >= 68) {
            QWoSetting::setValue("commandInput/height", h);
        }
    }
    QDockWidget *sftpDock = activeSftpDock();
    const bool curLeft = (m_sessionDock != nullptr && m_sessionDock->isVisible());
    const bool curRight = (m_sftpDock != nullptr && m_sftpDock->isVisible());
    const bool saveLeft = (sftpDock == m_sessionDock) ? m_defaultSftpDockVisible : m_defaultLeftDockVisible;
    const bool saveRight = (sftpDock == m_sftpDock) ? m_defaultSftpDockVisible : m_defaultRightDockVisible;
    m_applyingTabDockState = true;
    if(m_sessionDock && curLeft != saveLeft) {
        m_sessionDock->setVisible(saveLeft);
    }
    if(m_sftpDock && curRight != saveRight) {
        m_sftpDock->setVisible(saveRight);
    }
    saveSidebarLayout();
    QByteArray state = saveState();
    QWoSetting::setValue("mainwindow/lastLayout", state);
    if(m_sessionDock && m_sessionDock->isVisible() != curLeft) {
        m_sessionDock->setVisible(curLeft);
    }
    if(m_sftpDock && m_sftpDock->isVisible() != curRight) {
        m_sftpDock->setVisible(curRight);
    }
    m_applyingTabDockState = false;
    if(!QWoSetting::restoreTabsOnStartup()) {
        QWoSetting::setRestoreTabsOnStartup(false);
    }else if(m_shower) {
        int activeTabIdx = -1;
        const QByteArray tabsJson = m_shower->serializeOpenTabs(&activeTabIdx);
        QWoSetting::setValue("startup/lastTabs", QString::fromUtf8(tabsJson));
        QWoSetting::setValue("startup/lastActiveTabIndex", activeTabIdx);
    }
    QByteArray geom = saveGeometry();
    QWoSetting::setValue("mainwindow/geometry", geom);
}

void QWoMainWindow::resetWindowOpacity(bool on, int v)
{
    if(on) {
        setAttribute(Qt::WA_TranslucentBackground, true);
        setWindowOpacity(v / 100.0);
    }else{
        setAttribute(Qt::WA_TranslucentBackground, false);
        setWindowOpacity(1.0);
    }
}

bool QWoMainWindow::checkAdminLogin()
{
    if(!QKxVer::instance()->isFullFeather()) {
        return true;
    }
    QString pass = QWoSetting::adminPassword();
    if(pass.isEmpty()) {
        return true;
    }
    if(!QWoSetting::startupByAdmin()) {
        return true;
    }

    for(int i = 4; i >= 0; i--) {
        QInputDialog input(this);
        input.setWindowFlags(input.windowFlags() & ~Qt::WindowContextHelpButtonHint);
        input.setMinimumWidth(350);
        input.setWindowTitle(tr("Administrator login"));
        input.setLabelText(tr("Please input password to login application."));
        input.setTextEchoMode(QLineEdit::Password);
        int err = input.exec();
        if(err == 0) {
            return false;
        }
        QString hitTxt = input.textValue();
        if(pass == hitTxt) {
            return true;
        }
        QKxMessageBox::information(this, tr("Login failure"), tr("The password is wrong, %1 times left to try.").arg(i));
    }
    return false;
}

QWoShowerWidget *QWoMainWindow::activeShowerWidget()
{
    if(m_tab == nullptr) {
        return nullptr;
    }
    int idx = m_tab->currentIndex();
    if(idx < 0) {
        return nullptr;
    }
    QVariant v = m_tab->tabData(idx);
    QWoShowerWidget *impl = v.value<QWoShowerWidget*>();
    return impl;
}

QWoTermWidget *QWoMainWindow::activeTermWidget()
{
    QWoShowerWidget *shower = activeShowerWidget();
    if(shower == nullptr) {
        return nullptr;
    }
    QWoTermWidget *term = qobject_cast<QWoTermWidget*>(shower->lastFocusWidget());
    if(term != nullptr) {
        return term;
    }
    if(QWoTermWidgetImpl *impl = qobject_cast<QWoTermWidgetImpl*>(shower)) {
        QList<QPointer<QWoTermWidget>> terms = impl->termAll();
        for(int i = 0; i < terms.size(); ++i) {
            if(terms.at(i) != nullptr) {
                return terms.at(i);
            }
        }
    }
    return nullptr;
}

QWoTermWidget *QWoMainWindow::focusTermWidget()
{
    return nullptr;
}
