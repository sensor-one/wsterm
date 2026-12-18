#include <QtWidgets>
#include "qkxtermitem.h"
#include "qwoapplication.h"
#include "qwosetting.h"
#include "qwoshower.h"
#include "qwotermwidget.h"
#include "qwotermwidgetimpl.h"
#include "qwoptytermwidget.h"
#include "qwoptytermwidgetimpl.h"
#include "qwotelnettermwidget.h"
#include "qwotelnettermwidgetimpl.h"

// Use the actual tab and terminal classes without opening a window or starting
// the local shell. Only deliver the queued calls and deletions under test.
class PaneTestApp : public QWoApplication {
public:
    using QWoApplication::QWoApplication;
    QWidget *mainWindow() override { return nullptr; }
    EAppType type() override { return eMain; }
    void init() override {}
};

#define VERIFY(expr) do { if(!(expr)) { \
    fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #expr); return 1; \
} } while(false)

int main(int argc, char **argv)
{
    QTemporaryDir tmp;
    VERIFY(tmp.isValid());
    qputenv("APP_DATA_PATH", tmp.path().toUtf8());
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
        VERIFY(flA->attachWidget(flRemote, false));
        QWidget floatHost;
        flTabs.removeWidget(impl0);
        flBar.removeTab(0);
        impl0->setParent(&floatHost);
        struct TermAccess : QWoTermWidget {
            using QWoTermWidget::appendSeparatePaneActions;
        };
        QMenu floatMenu;
        static_cast<TermAccess*>(flA.data())->appendSeparatePaneActions(&floatMenu, false);
        VERIFY(floatMenu.actions().isEmpty());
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
        QTimer::singleShot(150, []() {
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

    puts("test_pane_lifecycle: PASS");
    return 0;
}
