#include <QtWidgets>
#include "qwoapplication.h"
#include "qwosetting.h"
#include "qwoshower.h"
#include "qwotermwidget.h"
#include "qwotermwidgetimpl.h"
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
    puts("test_pane_lifecycle: PASS");
    return 0;
}
