#include <QtWidgets>
#include <functional>
#include "qkxtermitem.h"
#include "qwoapplication.h"
#include "qwoquickcommandbar.h"
#include "qwosetting.h"
#include "qwoserialwidgetimpl.h"
#include "qwosessionttyproperty.h"
#include "qwossh.h"
#include "qwosshconf.h"
#include "qwosshtermwidget.h"
#include "qwoshower.h"
#include "qwotermwidget.h"
#include "qwotermwidgetimpl.h"
#include "qwopty.h"
#include "qwoptytermwidget.h"
#include "qwoptytermwidgetimpl.h"
#include "qwotelnettermwidget.h"
#include "qwotelnettermwidgetimpl.h"

// Exercise real tabs and context menus with a temporary profile.
class PaneTestApp : public QWoApplication {
public:
    using QWoApplication::QWoApplication;
    QWidget *mainWindow() override { return nullptr; }
    EAppType type() override { return eMain; }
    void init() override {}
};

// Capture the effective TERM without starting a real child process.
class RecordingPty : public QWoPty {
public:
    QString term;
    bool init(int, int, const QString &, const QString &value) override { term = value; return true; }
    bool cleanup() override { return true; }
    bool isRunning() override { return false; }
    void write(const QByteArray &) override {}
    void updateSize(int, int) override {}
    void onReadyRead() override {}
    void onFinished() override {}
    void onDelayUpdateSizeOnFirstTime() override {}
};

#define VERIFY(expr) do { if(!(expr)) { \
    fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #expr); return 1; \
} } while(false)

static bool inspectMenu(QWoTermWidget *pane, std::function<bool(QMenu *)> inspect)
{
    const QString root = qEnvironmentVariable("FOSTERM_REPO_ROOT", QDir::currentPath());
    if(!pane->termItem()->loadKeyTranslator(root + "/private/keytabs/default.keytab")) {
        return false;
    }
    bool ok = false;
    QTimer timeout;
    timeout.setSingleShot(true);
    QObject::connect(&timeout, &QTimer::timeout, []() {
        qFatal("Timeout waiting for terminal context menu or paste dialog");
    });
    timeout.start(5000);
    QTimer::singleShot(0, &timeout, [&]() {
        QPointer<QMenu> menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
        if(menu) {
            ok = inspect(menu);
            if(menu) {
                menu->close();
            }
        }
    });
    QContextMenuEvent ev(QContextMenuEvent::Keyboard, QPoint(20, 20));
    QCoreApplication::sendEvent(pane, &ev);
    return ok;
}

static bool saveTemporaryTab(QTabBar &tabs, int index, const QString &actionText, const QString &name)
{
    bool saved = false;
    QTimer timeout;
    QObject::connect(&timeout, &QTimer::timeout, []() { qFatal("Timeout saving temporary tab"); });
    timeout.start(5000);
    QTimer::singleShot(0, &timeout, [&]() {
        auto *menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
        if(!menu) {
            return;
        }
        for(auto *action : menu->actions()) {
            if(action->text() != actionText) {
                continue;
            }
            QTimer::singleShot(0, &timeout, [&]() {
                auto *dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
                if(dialog) {
                    auto *field = dialog->findChild<QLineEdit*>("name");
                    auto *save = dialog->findChild<QPushButton*>("btnSave");
                    if(field && save) {
                        field->setText(name);
                        save->click();
                        saved = true;
                    }else{
                        dialog->reject();
                    }
                }
            });
            action->trigger();
            break;
        }
        menu->close();
    });
    QMouseEvent click(QEvent::MouseButtonPress, tabs.tabRect(index).center(),
                      Qt::RightButton, Qt::RightButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&tabs, &click);
    return saved;
}

int main(int argc, char **argv)
{
    QTemporaryDir tmp;
    VERIFY(tmp.isValid());
    qputenv("APP_DATA_PATH", tmp.path().toUtf8());
    qputenv("QT_QPA_PLATFORM", "offscreen");
    PaneTestApp app(argc, argv);
    VERIFY(QDir(QKxSetting::applicationDataPath()) == QDir(tmp.path()));
    QTabBar bar;
    QWoShower tabs(&bar);
    auto at = [&](int i) {
        return qobject_cast<QWoTermWidgetImpl*>(bar.tabData(i).value<QWoShowerWidget*>());
    };
    auto add = [&](const QString &name) {
        tabs.openLocalShell({}, name);
        QCoreApplication::sendPostedEvents(at(bar.currentIndex()), QEvent::MetaCall);
    };
    auto flush = []() { QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); };

    VERIFY(!tabs.hasDefaultLocalShell());
    add("A");
    VERIFY(tabs.hasDefaultLocalShell());
    add("B");
    add("C");
    auto a = at(0)->termAll().first();
    auto b = at(1)->termAll().first();
    auto c = at(2)->termAll().first();
    tabs.mergeFromRightTabFor(at(0));
    tabs.mergeFromRightTabFor(at(0));
    VERIFY(bar.count() == 1 && at(0)->termCount() == 3);
    VERIFY(QMetaObject::invokeMethod(a, "onMovePaneToSeparateTab", Qt::DirectConnection));
    QCoreApplication::sendPostedEvents(&tabs, QEvent::MetaCall);
    flush();
    VERIFY(bar.count() == 2 && bar.currentIndex() == 1);
    VERIFY(at(0)->termCount() == 2 && at(0)->targetName() == "B" && at(0)->gid() == b->gid());
    VERIFY(b->implementWidget() == at(0) && c->implementWidget() == at(0));
    VERIFY(at(1)->targetName() == "A" && a->implementWidget() == at(1));
    tabs.seperateToRightTabFor(at(0));
    flush();
    VERIFY(bar.count() == 3 && at(1)->targetName() == "C");
    tabs.mergeFromRightTabFor(at(0));
    b->closeAndDelete();
    flush();
    VERIFY(!b && c && bar.count() == 2 && at(0)->targetName() == "C");
    const auto saved = QJsonDocument::fromJson(tabs.serializeOpenTabs()).array();
    VERIFY(saved.size() == 2 && saved.at(0).toObject()["title"] == "C"
           && saved.at(1).toObject()["title"] == "A");
    a->closeAndDelete();
    flush();
    VERIFY(!a && bar.count() == 1 && at(0)->termAll().first() == c);
    // Do not dispatch Telnet's queued reconnect. Only exercise its tab ownership.
    auto *remote = new QWoTelnetTermWidget("offline", 91);
    QCoreApplication::removePostedEvents(remote, QEvent::MetaCall);
    VERIFY(c->attachWidget(remote, false));
    tabs.seperateSingleTermToTab(c);
    flush();
    VERIFY(qobject_cast<QWoTelnetTermWidgetImpl*>(at(0)));
    VERIFY(at(0)->gid() == 91 && at(0)->targetName() == "offline");
    VERIFY(remote->implementWidget() == at(0) && c->implementWidget() == at(1));
    QWoSetting::setValue("startup/lastTabs", "old");
    QWoSetting::setValue("startup/lastActiveTabIndex", 2);
    QWoSetting::setRestoreTabsOnStartup(false);
    VERIFY(!QWoSetting::value("startup/lastTabs").isValid());
    VERIFY(!QWoSetting::value("startup/lastActiveTabIndex").isValid());

    // Regression 1: background tab primary-pane close promotes in place without stealing focus.
    {
        QTabBar bgBar;
        QWoShower bgTabs(&bgBar);
        auto bgAt = [&](int i) {
            return qobject_cast<QWoTermWidgetImpl*>(bgBar.tabData(i).value<QWoShowerWidget*>());
        };
        auto bgAdd = [&](const QString &name) {
            bgTabs.openLocalShell({}, name);
            QCoreApplication::sendPostedEvents(bgAt(bgBar.currentIndex()), QEvent::MetaCall);
        };
        bgAdd("BG_A");
        bgAdd("BG_B");
        bgAdd("ACTIVE_C");
        auto bgA = bgAt(0)->termAll().first();
        auto bgB = bgAt(1)->termAll().first();
        bgTabs.mergeFromRightTabFor(bgAt(0));
        bgBar.setCurrentIndex(1);
        bgTabs.setCurrentWidget(bgAt(1));
        QWoShowerWidget *activeC = bgAt(1);
        bgA->closeAndDelete();
        flush();
        VERIFY(!bgA && bgB);
        VERIFY(bgBar.count() == 2 && bgBar.currentIndex() == 1);
        VERIFY(bgTabs.currentWidget() == activeC && bgAt(1) == activeC);
        VERIFY(bgAt(0)->targetName() == "BG_B" && bgAt(0)->gid() == bgB->gid());
    }

    // Regression 2: closing primary pane while floated promotes surviving pane on restore,
    // and float context menu omits docked-only separate-pane actions.
    {
        QTabBar flBar;
        QWoShower flTabs(&flBar);
        auto flAt = [&](int i) {
            return qobject_cast<QWoTermWidgetImpl*>(flBar.tabData(i).value<QWoShowerWidget*>());
        };
        flTabs.openLocalShell({}, "FLT_A");
        QCoreApplication::sendPostedEvents(flAt(0), QEvent::MetaCall);
        auto *impl0 = flAt(0);
        auto flA = impl0->termAll().first();
        auto *flRemote = new QWoTelnetTermWidget("flt-telnet", 92);
        QCoreApplication::removePostedEvents(flRemote, QEvent::MetaCall);
        VERIFY(flA->attachWidget(flRemote, false));
        QWidget floatHost;
        flTabs.removeWidget(impl0);
        flBar.removeTab(0);
        impl0->setParent(&floatHost);
        VERIFY(inspectMenu(flA, [](QMenu *menu) {
            bool hasPaste = false;
            for(auto *action : menu->actions()) {
                if(!action->isVisible()) {
                    continue;
                }
                if(action->text() == "Move pane to separate tab"
                   || action->text() == "Restore all panes to separate tabs") {
                    return false;
                }
                hasPaste |= action->text() == "Paste";
            }
            return hasPaste;
        }));
        flA->closeAndDelete();
        flush();
        VERIFY(!flA && flRemote);
        VERIFY(flTabs.restoreSession(impl0));
        flush();
        VERIFY(flBar.count() == 1);
        VERIFY(qobject_cast<QWoTelnetTermWidgetImpl*>(flAt(0)) != nullptr);
        VERIFY(flAt(0)->targetName() == "flt-telnet" && flAt(0)->gid() == 92);
        VERIFY(flRemote->implementWidget() == flAt(0));
        const auto flSaved = QJsonDocument::fromJson(flTabs.serializeOpenTabs()).array();
        VERIFY(flSaved.isEmpty());
    }

    // Regression 3: seperateToRightTabFor keeps primary pane & protocol even if tab was renamed
    // to match a secondary pane of another protocol.
    {
        QTabBar sepBar;
        QWoShower sepTabs(&sepBar);
        auto sepAt = [&](int i) {
            return qobject_cast<QWoTermWidgetImpl*>(sepBar.tabData(i).value<QWoShowerWidget*>());
        };
        sepTabs.openLocalShell({}, "SEP_PTY");
        QCoreApplication::sendPostedEvents(sepAt(0), QEvent::MetaCall);
        auto ptyPane = sepAt(0)->termAll().first();
        auto *telPane = new QWoTelnetTermWidget("shared-name", 93);
        VERIFY(ptyPane->attachWidget(telPane, false));
        sepAt(0)->setTargetName("shared-name");
        sepTabs.seperateToRightTabFor(sepAt(0));
        flush();
        VERIFY(sepBar.count() == 2);
        VERIFY(qobject_cast<QWoPtyTermWidgetImpl*>(sepAt(0)) != nullptr);
        VERIFY(qobject_cast<QWoPtyTermWidget*>(sepAt(0)->termAll().value(0)) == ptyPane);
        VERIFY(sepAt(0)->targetName() == ptyPane->target() && sepBar.tabText(0) == ptyPane->target());
        VERIFY(qobject_cast<QWoTelnetTermWidgetImpl*>(sepAt(1)) != nullptr);
        VERIFY(qobject_cast<QWoTelnetTermWidget*>(sepAt(1)->termAll().value(0)) == telPane);
    }

    // Regression 4: closing a pane while its modal multi-line paste dialog is open must not crash.
    {
        QWoSetting::setConfirmMultiLinePaste(true);
        QTabBar pBar;
        QWoShower pTabs(&pBar);
        pTabs.openLocalShell({}, "PASTE_CLOSE");
        auto *pImpl = qobject_cast<QWoTermWidgetImpl*>(pBar.tabData(0).value<QWoShowerWidget*>());
        QCoreApplication::sendPostedEvents(pImpl, QEvent::MetaCall);
        QPointer<QWoTermWidget> pPane = pImpl->termAll().first();
        QByteArray sent;
        QObject::connect(pPane->termItem(), &QKxTermItem::sendData,
                         [&](const QByteArray &b) { sent.append(b); });
        QGuiApplication::clipboard()->setText("cmd1\ncmd2");
        QTimer::singleShot(15, [pPane]() {
            if(pPane) {
                pPane->closeAndDelete();
                QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
            }
        });
        QTimer::singleShot(150, &pTabs, []() {
            for(QWidget *w : QApplication::topLevelWidgets()) {
                if(auto *d = qobject_cast<QDialog*>(w)) {
                    d->reject();
                }
            }
        });
        pPane->termItem()->tryToPaste();
        flush();
        VERIFY(!pPane && sent.isEmpty());
    }

    // Select Paste through SSH's actual menu. The pane dies inside the nested dialog loop.
    {
        QWoSetting::setConfirmMultiLinePaste(true);
        QGuiApplication::clipboard()->setText("first\nsecond");
        QPointer<QWoSshTermWidget> ssh = new QWoSshTermWidget("offline-ssh", 94);
        QCoreApplication::removePostedEvents(ssh, QEvent::MetaCall);
        VERIFY(c->attachWidget(ssh, false));
        QByteArray sent;
        QObject::connect(ssh->termItem(), &QKxTermItem::sendData, [&](const QByteArray &b) { sent += b; });
        bool dialogOpened = false;
        VERIFY(inspectMenu(ssh, [&](QMenu *menu) {
            for(auto *action : menu->actions()) {
                if(action->text() == "Paste" && action->isEnabled()) {
                    QTimer::singleShot(0, ssh, [&]() {
                        auto *dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
                        dialogOpened = dialog && dialog->windowTitle() == "Multi-line Paste";
                        ssh->closeAndDelete();
                    });
                    menu->setActiveAction(action);
                    QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
                    QCoreApplication::sendEvent(menu, &enter);
                    return true;
                }
            }
            return false;
        }));
        VERIFY(dialogOpened && !ssh && sent.isEmpty());
    }

    // Save a temporary connection under a new name, then rename it while it is
    // a secondary pane. A local shell with the same title must stay independent.
    {
        auto *conf = QWoSshConf::instance();
        conf->refresh();
        HostInfo hi;
        hi.name = "temporary";
        hi.type = Telnet;
        hi.host = "192.0.2.1";
        hi.port = 23;
        hi.group = "Default";
        const QString temp = conf->registerTempHost(hi);
        auto *pane = new QWoTelnetTermWidget(temp, 95);
        QCoreApplication::removePostedEvents(pane, QEvent::MetaCall);
        add("saved");
        auto local = at(2)->termAll().first();
        VERIFY(local->attachWidget(pane, false));
        tabs.seperateSingleTermToTab(pane);
        hi.name = "saved";
        VERIFY(conf->promoteTempHost(temp, hi));
        QWoShowerWidget *savedTab = at(3);
        savedTab->setTargetName(hi.name);
        VERIFY(pane->target() == hi.name && !conf->existsAny(temp));
        tabs.mergeFromRightTabFor(at(2));
        tabs.seperateToRightTabFor(at(2));
        flush();
        VERIFY(at(3)->targetName() == hi.name && conf->exists(at(3)->targetName()));
        const auto afterSave = QJsonDocument::fromJson(tabs.serializeOpenTabs()).array();
        VERIFY(!afterSave.isEmpty() && afterSave.last().toObject()["target"] == hi.name);
        tabs.mergeFromRightTabFor(at(2));
        hi.name = "renamed";
        VERIFY(conf->renameAndSave("saved", hi));
        VERIFY(pane->target() == hi.name && local->target() == "saved");
        tabs.seperateToRightTabFor(at(2));
        flush();
        VERIFY(at(3)->targetName() == hi.name && at(3)->gid() == 95);
        VERIFY(bar.tabText(3) == hi.name && conf->exists(pane->target()));
        hi.name = "final";
        VERIFY(conf->renameAndSave("renamed", hi));
        VERIFY(pane->target() == hi.name && at(3)->targetName() == hi.name);
        const auto entries = QJsonDocument::fromJson(tabs.serializeOpenTabs()).array();
        VERIFY(!entries.isEmpty() && entries.last().toObject()["target"] == hi.name);
    }

    // Quick command button width customization: Auto, Minimum width, Fixed uniform width + elision.
    {
        VERIFY(QWoQuickCommandBar::resolveButtonWidth(18, 12, 0, false) == 30);
        VERIFY(QWoQuickCommandBar::resolveButtonWidth(6, 12, 0, false) == 22);
        VERIFY(QWoQuickCommandBar::resolveButtonWidth(18, 12, 100, false) == 100);
        VERIFY(QWoQuickCommandBar::resolveButtonWidth(140, 12, 100, false) == 152);
        VERIFY(QWoQuickCommandBar::resolveButtonWidth(140, 12, 100, true) == 100);
        VERIFY(QWoQuickCommandBar::resolveButtonWidth(18, 12, 10, true) == 24);
        VERIFY(QWoQuickCommandBar::resolveButtonWidth(18, 12, 500, true) == 300);

        QWoSetting::setQuickCommandButtonWidth(0);
        QWoSetting::setQuickCommandButtonFixedWidth(false);
        VERIFY(QWoSetting::quickCommandButtonWidth() == 0);
        VERIFY(!QWoSetting::quickCommandButtonFixedWidth());
        QWoSetting::setQuickCommandButtonWidth(15);
        VERIFY(QWoSetting::quickCommandButtonWidth() == 24);
        QWoSetting::setQuickCommandButtonWidth(450);
        VERIFY(QWoSetting::quickCommandButtonWidth() == 300);

        QuickCommandItem shortItem;
        shortItem.id = "short-1";
        shortItem.label = "ll";
        shortItem.command = "ls -la";
        QuickCommandItem longItem;
        longItem.id = "long-1";
        longItem.label = "VeryLongProductionDeploymentCommandName";
        longItem.command = "deploy.sh";
        QVariantList savedCmds;
        savedCmds << shortItem.toVariantMap() << longItem.toVariantMap();
        QWoSetting::setValue("quickCommandBar/initialized", true);
        QWoSetting::setValue("quickCommandBar/items", savedCmds);
        QWoSetting::setValue("quickCommandBar/group", "All");

        QWoSetting::setQuickCommandButtonWidth(0);
        QWoSetting::setQuickCommandButtonFixedWidth(false);
        QWoQuickCommandBar cmdBar;
        auto findBtn = [&](const QString &id) -> QToolButton* {
            for(QToolButton *b : cmdBar.findChildren<QToolButton*>("quickCmdBtn")) {
                if(b->property("quickCmdId").toString() == id) {
                    return b;
                }
            }
            return nullptr;
        };
        QToolButton *autoShort = findBtn("short-1");
        QToolButton *autoLong = findBtn("long-1");
        VERIFY(autoShort && autoLong && autoShort->width() < 80 && autoLong->width() > autoShort->width());

        QWoSetting::setQuickCommandButtonWidth(110);
        QWoSetting::setQuickCommandButtonFixedWidth(false);
        cmdBar.reload();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QToolButton *minShort = findBtn("short-1");
        QToolButton *minLong = findBtn("long-1");
        VERIFY(minShort && minLong && minShort->width() == 110 && minLong->width() >= 110);
        VERIFY(minLong->text() == longItem.label);

        QWoSetting::setQuickCommandButtonWidth(90);
        QWoSetting::setQuickCommandButtonFixedWidth(true);
        cmdBar.reload();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QToolButton *fixShort = findBtn("short-1");
        QToolButton *fixLong = findBtn("long-1");
        VERIFY(fixShort && fixLong && fixShort->width() == 90 && fixLong->width() == 90);
        VERIFY(fixLong->toolTip().startsWith(longItem.label + "\n"));

        // Popup buttons must fit the screen even when the bar keeps the full label.
        longItem.label = QString(210, QLatin1Char('W'));
        QWoSetting::setValue("quickCommandBar/items", QVariantList{longItem.toVariantMap()});
        QWoSetting::setQuickCommandButtonFixedWidth(false);
        for(int width : {0, 110}) {
            QWoSetting::setQuickCommandButtonWidth(width);
            QWoQuickCommandBar overflowBar;
            overflowBar.resize(480, 28);
            overflowBar.show();
            app.processEvents();
            app.processEvents();
            auto *scroll = overflowBar.findChild<QScrollArea*>("quickCmdScroll");
            VERIFY(scroll && scroll->horizontalScrollBar()->maximum() > 0);
            auto *hbar = scroll->horizontalScrollBar();
            hbar->setValue(qMin(120, hbar->maximum()));
            const int offset = hbar->value();
            QPointer<QToolButton> original = overflowBar.findChild<QToolButton*>("quickCmdBtn");
            VERIFY(original && offset > 0);
            const int oldWidth = original->width();
            QFont larger = original->font();
            larger.setPixelSize(original->fontMetrics().height() * 2);
            original->setFont(larger);
            overflowBar.refreshDisplayMetrics();
            app.processEvents();
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
            VERIFY(original && original->width() > oldWidth);
            VERIFY(hbar->value() == offset);
            VERIFY(QMetaObject::invokeMethod(&overflowBar, "onOverflowClicked", Qt::DirectConnection));
            app.processEvents();
            auto popup = overflowBar.findChild<QFrame*>("quickCmdOverflowPopup");
            VERIFY(popup && popup->isVisible());
            VERIFY(app.primaryScreen()->availableGeometry().contains(popup->geometry()));
            auto button = popup->findChild<QToolButton*>("quickCmdBtn");
            VERIFY(button && button->text().size() < longItem.label.size());
            VERIFY(button->toolTip().startsWith(longItem.label + "\n"));
            VERIFY(button->width() < popup->width());
            popup->close();
        }
    }

    // Terminal type ($TERM) UI roundtrip + SSH shell propagation
    {
        QWoSetting::setTtyDefault({});
        QWoSetting::setLocalShell({});
        QWoSessionTTYProperty dlgRemote(QWoSessionTTYProperty::ETTY_RemoteTarget);
        QComboBox *termCombo = dlgRemote.findChild<QComboBox*>("termTypeCombo");
        VERIFY(termCombo != nullptr && !termCombo->isEditable());
        VERIFY(termCombo->findData("xterm-256color") >= 0 && termCombo->findData("vt100") >= 0 && termCombo->findData("dumb") >= 0);

        dlgRemote.setCustom({});
        VERIFY(termCombo->currentData().toString().isEmpty());
        VERIFY(QMetaObject::invokeMethod(&dlgRemote, "onButtonSaveClicked", Qt::DirectConnection));
        VERIFY(!dlgRemote.result().contains("termType"));
        VERIFY(WoTerminalType::resolve(dlgRemote.result(), QWoSetting::ttyDefault(), "xterm") == "xterm");
        QWoSetting::setTtyDefault({{"termType", "vt220"}});
        dlgRemote.setCustom({{"fontSize", 15}});
        VERIFY(termCombo->currentData().toString().isEmpty());
        VERIFY(QMetaObject::invokeMethod(&dlgRemote, "onButtonSaveClicked", Qt::DirectConnection));
        VERIFY(!dlgRemote.result().contains("termType"));
        VERIFY(WoTerminalType::resolve(dlgRemote.result(), QWoSetting::ttyDefault(), "xterm") == "vt220");

        QVariantMap custom;
        custom.insert("termType", "vt100");
        dlgRemote.setCustom(custom);
        VERIFY(termCombo->currentData().toString() == "vt100");

        termCombo->setCurrentIndex(termCombo->findData("dumb"));
        VERIFY(QMetaObject::invokeMethod(&dlgRemote, "onButtonSaveClicked", Qt::DirectConnection));
        VERIFY(dlgRemote.result().value("termType").toString() == "dumb");

        // Imported non-preset termType is dynamically appended and preserved in pure dropdown mode.
        custom.insert("termType", "scoansi");
        dlgRemote.setCustom(custom);
        VERIFY(termCombo->currentData().toString() == "scoansi");
        VERIFY(QMetaObject::invokeMethod(&dlgRemote, "onButtonSaveClicked", Qt::DirectConnection));
        VERIFY(dlgRemote.result().value("termType").toString() == "scoansi");

        termCombo->setCurrentIndex(0);
        VERIFY(QMetaObject::invokeMethod(&dlgRemote, "onButtonSaveClicked", Qt::DirectConnection));
        VERIFY(!dlgRemote.result().contains("termType"));

        // Invalid settings fall through to the configured default, like the wire protocols.
        custom.insert("termType", "bad/term\n");
        dlgRemote.setCustom(custom);
        VERIFY(termCombo->currentData().toString().isEmpty());
        VERIFY(QMetaObject::invokeMethod(&dlgRemote, "onButtonSaveClicked", Qt::DirectConnection));
        VERIFY(!dlgRemote.result().contains("termType"));

        auto *conf = QWoSshConf::instance();
        HostInfo host;
        host.name = "term-overrides";
        host.type = Telnet;
        host.host = "192.0.2.44";
        host.port = 23;
        host.group = "Default";
        host.updateConfigure(Telnet, {{"termType", "MyTerm"}, {"fontSize", 19}});
        VERIFY(conf->modifyOrAppend(host));
        const QString temp = conf->registerTempHost(host);
        QWoSetting::setLocalShell({{"termType", "ansi"}, {"shellPath", "test-shell"}});
        RecordingPty pty;
        VERIFY(pty.start(80, 25, "test-shell") && pty.term == "ansi");

        QWoSessionTTYProperty dlgSerial(QWoSessionTTYProperty::ETTY_SerialPort);
        dlgSerial.setCustom({});
        VERIFY(dlgSerial.findChild<QComboBox*>("termTypeCombo") == nullptr);
        VERIFY(QMetaObject::invokeMethod(&dlgSerial, "onButtonSaveToAllClicked", Qt::DirectConnection));
        VERIFY(QWoSetting::ttyDefault().value("termType").toString() == "vt220");
        VERIFY(QWoSetting::localShell().value("termType").toString() == "ansi");
        QWoSshConf afterSerial(QWoSetting::sshServerDbPath());
        VERIFY(afterSerial.refresh());
        VERIFY(afterSerial.find(host.name).configure(Telnet).value("termType").toString() == "MyTerm");
        for(const QString &name : {host.name, temp}) {
            const auto cfg = conf->find(name).configure(Telnet);
            VERIFY(cfg.value("termType").toString() == "MyTerm" && !cfg.contains("fontSize"));
        }

        QWoSessionTTYProperty dlgLocal(QWoSessionTTYProperty::ETTY_LocalShell);
        dlgLocal.setCustom(QWoSetting::localShell());
        auto *localCombo = dlgLocal.findChild<QComboBox*>("termTypeCombo");
        VERIFY(localCombo && localCombo->currentData().toString() == "ansi");
        localCombo->setCurrentIndex(localCombo->findData("vt100"));
        VERIFY(QMetaObject::invokeMethod(&dlgLocal, "onButtonSaveToAllClicked", Qt::DirectConnection));
        VERIFY(!QWoSetting::localShell().contains("termType"));
        VERIFY(QWoSetting::localShell().value("shellPath").toString() == "test-shell");
        VERIFY(pty.start(80, 25, "test-shell") && pty.term == "vt100");
        QWoSshConf afterLocal(QWoSetting::sshServerDbPath());
        VERIFY(afterLocal.refresh() && afterLocal.exists(host.name) && !afterLocal.exists(temp));
        VERIFY(!afterLocal.find(host.name).configure(Telnet).contains("termType"));
        VERIFY(!conf->find(host.name).configure(Telnet).contains("termType"));
        VERIFY(conf->isTempHost(temp) && !conf->exists(temp));
        VERIFY(!conf->find(temp).configure(Telnet).contains("termType"));

        dlgRemote.setCustom({});
        VERIFY(QMetaObject::invokeMethod(&dlgRemote, "onButtonSaveToAllClicked", Qt::DirectConnection));
        VERIFY(QWoSetting::ttyDefault().value("termType").toString() == "vt100");
        QWoSessionTTYProperty defaults(QWoSessionTTYProperty::ETTY_Default);
        auto *defaultCombo = defaults.findChild<QComboBox*>("termTypeCombo");
        VERIFY(defaultCombo && defaultCombo->currentData().toString() == "vt100");
        defaultCombo->setCurrentIndex(0);
        VERIFY(QMetaObject::invokeMethod(&defaults, "onButtonSaveClicked", Qt::DirectConnection));
        VERIFY(!QWoSetting::ttyDefault().contains("termType"));
        VERIFY(pty.start(80, 25, "test-shell") && pty.term.isEmpty());

        QWoSshShell *sh = QWoSshFactory::instance()->createShell(false);
        VERIFY(sh != nullptr);
        VERIFY(sh->terminalType() == QByteArray("xterm-256color"));
        sh->setTerminalType("vt220");
        VERIFY(sh->terminalType() == QByteArray("vt220"));
        sh->setTerminalType("bad;term");
        VERIFY(sh->terminalType() == QByteArray("xterm-256color"));
        delete sh;
    }

    // Per-session Quick Command Bar group memory, isolation, persistence, temp sessions, and rename migration
    {
        QuickCommandItem itemA;
        itemA.id = "grp-a-1";
        itemA.label = "ShowVer";
        itemA.command = "show version";
        itemA.group = "Cisco";
        QuickCommandItem itemB;
        itemB.id = "grp-b-1";
        itemB.label = "SysStatus";
        itemB.command = "uptime";
        itemB.group = "Linux";
        QWoSetting::setValue("quickCommandBar/initialized", true);
        QWoSetting::setValue("quickCommandBar/items", QVariantList{itemA.toVariantMap(), itemB.toVariantMap()});
        QWoSetting::setValue("quickCommandBar/group", "All");
        QWoSetting::setValue("quickCommandBar/sessionGroups", QVariantMap());

        QTabBar sessionTabs;
        QWoShower sessions(&sessionTabs);
        QWoQuickCommandBar bar;
        QComboBox *grpCombo = bar.findChild<QComboBox*>("quickCmdGroupCombo");
        VERIFY(grpCombo != nullptr);
        VERIFY(bar.currentGroup() == "All");

        // Session A chooses Cisco -> does NOT affect global default or Session B
        bar.setActiveSession("session:HostA", true);
        VERIFY(bar.currentGroup() == "All");
        grpCombo->setCurrentIndex(grpCombo->findData("Cisco"));
        VERIFY(bar.currentGroup() == "Cisco");
        VERIFY(QWoSetting::value("quickCommandBar/group").toString() == "All");

        // Switch to Session B -> stays at global default "All"
        bar.setActiveSession("session:HostB", true);
        VERIFY(bar.currentGroup() == "All");
        grpCombo->setCurrentIndex(grpCombo->findData("Linux"));
        VERIFY(bar.currentGroup() == "Linux");

        // Switch back to Session A -> restores Cisco; reload() keeps active session's group
        bar.setActiveSession("session:HostA", true);
        VERIFY(bar.currentGroup() == "Cisco");
        bar.reload();
        VERIFY(bar.currentGroup() == "Cisco");

        // Temp session remembers group in memory without writing to persistent settings
        bar.setActiveSession("temp:Quick1", false);
        VERIFY(bar.currentGroup() == "All");
        grpCombo->setCurrentIndex(grpCombo->findData("Linux"));
        VERIFY(bar.currentGroup() == "Linux");
        VERIFY(!QWoSetting::value("quickCommandBar/sessionGroups").toMap().contains("temp:Quick1"));
        bar.setActiveSession("session:HostA", true);
        VERIFY(bar.currentGroup() == "Cisco");
        bar.setActiveSession("temp:Quick1", false);
        VERIFY(bar.currentGroup() == "Linux");

        // Migrating temp session -> saved session persists its chosen group
        bar.migrateSessionGroup("temp:Quick1", false, "session:SavedQuick1", true);
        VERIFY(QWoSetting::value("quickCommandBar/sessionGroups").toMap().value("session:SavedQuick1").toString() == "Linux");

        // Renaming saved session migrates its group binding
        bar.migrateSessionGroup("session:HostA", true, "session:HostA-Renamed", true);
        const QVariantMap persisted = QWoSetting::value("quickCommandBar/sessionGroups").toMap();
        VERIFY(!persisted.contains("session:HostA")
               && persisted.value("session:HostA-Renamed").toString() == "Cisco");

        // Exercise both save actions with two tabs referencing the same temporary host.
        auto *conf = QWoSshConf::instance();
        HostInfo hi;
        hi.name = "QuickShared";
        hi.type = Telnet;
        hi.host = "192.0.2.2";
        hi.port = 23;
        hi.group = "QuickTest";
        const QString temp = conf->registerTempHost(hi);
        sessions.openLocalShell({}, "quick-test-shell");
        auto tabAt = [&](int i) {
            return qobject_cast<QWoTermWidgetImpl*>(sessionTabs.tabData(i).value<QWoShowerWidget*>());
        };
        QCoreApplication::sendPostedEvents(tabAt(0), QEvent::MetaCall);
        for(int i = 0; i < 2; ++i) {
            auto *pane = new QWoTelnetTermWidget(temp, 100 + i);
            QCoreApplication::removePostedEvents(pane, QEvent::MetaCall);
            VERIFY(tabAt(0)->termAll().first()->attachWidget(pane, false));
            sessions.seperateSingleTermToTab(pane);
        }
        VERIFY(sessionTabs.count() == 3);
        auto activate = [&](int index) {
            auto *impl = tabAt(index);
            bar.setActiveTerminal(impl, impl->termAll().first());
        };
        activate(1);
        VERIFY(bar.activeSessionKey() == "temp:" + temp);
        grpCombo->setCurrentIndex(grpCombo->findData("Linux"));
        VERIFY(saveTemporaryTab(sessionTabs, 1, "Save as Session...", "QuickSaved"));
        VERIFY(tabAt(1)->targetName() == "QuickSaved" && conf->isTempHost(temp));
        activate(1);
        VERIFY(bar.activeSessionKey() == "session:QuickSaved" && bar.currentGroup() == "Linux");
        grpCombo->setCurrentIndex(grpCombo->findData("Cisco"));
        activate(2);
        VERIFY(bar.activeSessionKey() == "temp:" + temp && bar.currentGroup() == "Linux");
        VERIFY(saveTemporaryTab(sessionTabs, 2, "Edit this session", "QuickEdited"));
        activate(2);
        VERIFY(!conf->isTempHost(temp) && bar.activeSessionKey() == "session:QuickEdited");
        VERIFY(bar.currentGroup() == "Linux");

        // The shower updates the active destination before the bar receives serverRenamed.
        const auto sync = QObject::connect(&sessions, &QWoShower::activeTargetsChanged, &bar, [&]() { activate(2); });
        HostInfo edited = conf->find("QuickEdited");
        edited.name = "QuickRenamed";
        VERIFY(conf->renameAndSave("QuickEdited", edited));
        VERIFY(bar.activeSessionKey() == "session:QuickRenamed");
        VERIFY(bar.currentGroup() == "Linux" && grpCombo->currentData() == "Linux");
        VERIFY(!QWoSetting::value("quickCommandBar/sessionGroups").toMap().contains("session:QuickEdited"));
        QObject::disconnect(sync);
        VERIFY(conf->removeServer(edited.name));
        VERIFY(conf->modifyOrAppend(edited));
        activate(2);
        VERIFY(bar.currentGroup() == "All");

        // The last reference can be a secondary pane or a whole tab containing it.
        for(bool closeTab : {false, true}) {
            VERIFY(conf->registerTempHost(hi) == temp);
            auto *pane = new QWoTelnetTermWidget(temp, 103);
            QCoreApplication::removePostedEvents(pane, QEvent::MetaCall);
            VERIFY(tabAt(0)->termAll().first()->attachWidget(pane, false));
            bar.setActiveTerminal(tabAt(0), pane);
            VERIFY(bar.activeSessionKey() == "temp:" + temp && bar.currentGroup() == "All");
            grpCombo->setCurrentIndex(grpCombo->findData("Cisco"));
            if(closeTab) {
                sessions.closeSession(0, true);
            }else{
                pane->closeAndDelete();
            }
            flush();
            VERIFY(!conf->isTempHost(temp) && bar.currentGroup() == "All");
        }

        // Focus entering a serial terminal must not move its group into the host namespace.
        QWoSerialWidgetImpl serial("COM999", 102, &sessionTabs);
        QCoreApplication::removePostedEvents(&serial, QEvent::MetaCall);
        auto *serialPane = serial.findChild<QWoTermWidget*>();
        VERIFY(serialPane != nullptr);
        bar.setActiveTerminal(&serial, nullptr);
        VERIFY(bar.activeSessionKey() == "serial:COM999");
        grpCombo->setCurrentIndex(grpCombo->findData("Cisco"));
        bar.setActiveTerminal(&serial, serialPane);
        VERIFY(bar.activeSessionKey() == "serial:COM999" && bar.currentGroup() == "Cisco");
        grpCombo->setCurrentIndex(grpCombo->findData("Linux"));
        VERIFY(!QWoSetting::value("quickCommandBar/sessionGroups").toMap().contains("session:COM999"));
        hi.name = "QuickSerial";
        hi.type = SerialPort;
        VERIFY(conf->modifyOrAppend(hi));
        serial.setTargetName(hi.name);
        bar.setActiveTerminal(&serial, serialPane);
        VERIFY(bar.activeSessionKey() == "session:QuickSerial" && bar.currentGroup() == "All");
        grpCombo->setCurrentIndex(grpCombo->findData("Cisco"));
        VERIFY(conf->removeServerByGroup(hi.group));
        VERIFY(!conf->exists(hi.name) && bar.currentGroup() == "All");

        // Fresh QWoQuickCommandBar instance (simulating restart) restores per-session groups
        QWoQuickCommandBar restartedBar;
        restartedBar.setActiveSession("session:HostA-Renamed", true);
        VERIFY(restartedBar.currentGroup() == "Cisco");
        restartedBar.setActiveSession("session:HostB", true);
        VERIFY(restartedBar.currentGroup() == "Linux");
        restartedBar.setActiveSession("session:SavedQuick1", true);
        VERIFY(restartedBar.currentGroup() == "Linux");
        restartedBar.setActiveSession("session:BrandNewHost", true);
        VERIFY(restartedBar.currentGroup() == "All");

        // Missing/deleted group falls back cleanly to All
        QWoSetting::setValue("quickCommandBar/items", QVariantList{itemB.toVariantMap()});
        restartedBar.reload();
        restartedBar.setActiveSession("session:HostA-Renamed", true);
        VERIFY(restartedBar.currentGroup() == "All");
    }

    puts("test_pane_lifecycle: PASS");
    return 0;
}
