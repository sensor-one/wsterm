#include <QApplication>
#include <QClipboard>
#include <QDir>
#include <QEventLoop>
#include <QMouseEvent>
#include <QTimer>
#include <iostream>
#include "qkxtermitem.h"

class TestTermItem : public QKxTermItem {
public:
    using QKxTermItem::QKxTermItem;
    void triggerPress(Qt::MouseButton btn, const QPoint &pt, Qt::KeyboardModifiers mods = Qt::NoModifier) {
        QMouseEvent ev(QEvent::MouseButtonPress, pt, btn, btn, mods);
        mousePressEvent(&ev);
    }
    void triggerMove(Qt::MouseButtons btns, const QPoint &pt, Qt::KeyboardModifiers mods = Qt::NoModifier) {
        QMouseEvent ev(QEvent::MouseMove, pt, Qt::NoButton, btns, mods);
        mouseMoveEvent(&ev);
    }
    void triggerRelease(Qt::MouseButton btn, const QPoint &pt, Qt::KeyboardModifiers mods = Qt::NoModifier) {
        QMouseEvent ev(QEvent::MouseButtonRelease, pt, btn, Qt::NoButton, mods);
        mouseReleaseEvent(&ev);
    }
    void triggerDoubleClick(Qt::MouseButton btn, const QPoint &pt, Qt::KeyboardModifiers mods = Qt::NoModifier) {
        QMouseEvent ev(QEvent::MouseButtonDblClick, pt, btn, btn, mods);
        mouseDoubleClickEvent(&ev);
    }
};

static QString repoRoot() {
    QByteArray env = qgetenv("FOSTERM_REPO_ROOT");
    if (!env.isEmpty()) {
        return QDir::fromNativeSeparators(QString::fromLocal8Bit(env));
    }
    return QDir::cleanPath(QCoreApplication::applicationDirPath() + QStringLiteral("/.."));
}

static bool check(bool cond, const char *msg) {
    if (!cond) {
        std::cerr << "FAIL: " << msg << std::endl;
        return false;
    }
    std::cout << "PASS: " << msg << std::endl;
    return true;
}

static void waitMs(int ms) {
    QEventLoop loop;
    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
    loop.exec();
}

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    const QString root = repoRoot();

    TestTermItem term;
    term.loadColorSchema(root + QStringLiteral("/private/themes/Ubuntu.theme"));
    term.loadKeyTranslator(root + QStringLiteral("/private/keytabs/default.keytab"));
    term.setTerminalFont(QStringLiteral("Consolas"), 12);
    term.resize(800, 400);
    term.show();
    app.processEvents();
    term.clearAll();
    term.parse("HELLO_WORLD_LINE_ONE\r\nSECOND_LINE_ABCDEFGH\r\n");
    app.processEvents();

    QByteArray sent;
    QObject::connect(&term, &QKxTermItem::sendData, [&](const QByteArray &b) {
        sent += b;
    });

    bool ok = true;

    // 1. Test OSC 52
    QString bigPayload = QString::fromUtf8("中文复制测试_AGY_CODEX_") + QString(1200, QChar('X'));
    term.parse(QByteArray("\033]52;c;") + bigPayload.toUtf8().toBase64() + "\007");
    ok &= check(QGuiApplication::clipboard()->text() == bigPayload,
                "OSC 52 (BEL, >1KB UTF-8 Chinese) copies cleanly to clipboard");

    QString clipVal = QStringLiteral("PASTED_TEXT_123");
    QGuiApplication::clipboard()->setText(clipVal);

    // Enable TUI mouse mode (?1000h + ?1006h)
    term.parse("\033[?1000h\033[?1006h");

    // 2. Mode 0 (DEFAULT: ETM_RightPasteMiddleMenu)
    ok &= check(term.tuiMouseRightClickMode() == QKxTermItem::ETM_RightPasteMiddleMenu,
                "Default TUI right-click mode is ETM_RightPasteMiddleMenu");

    sent.clear();
    term.triggerPress(Qt::RightButton, QPoint(50, 40));
    term.triggerRelease(Qt::RightButton, QPoint(50, 40));
    ok &= check(sent == clipVal.toUtf8(),
                "Mode 0 (Default): Plain Right-Click pastes clipboard immediately without sending mouse report");

    sent.clear();
    term.triggerPress(Qt::MiddleButton, QPoint(50, 40));
    term.triggerRelease(Qt::MiddleButton, QPoint(50, 40));
    ok &= check(sent.contains("\033[<2;") && sent.contains("M") && sent.contains("m"),
                "Mode 0 (Default): Middle-Click sends SGR right-click (button=2) to TUI app");

    sent.clear();
    term.triggerPress(Qt::RightButton, QPoint(50, 40), Qt::AltModifier);
    term.triggerRelease(Qt::RightButton, QPoint(50, 40), Qt::NoModifier);
    ok &= check(sent.contains("\033[<2;") && sent.contains("M") && sent.contains("m") && !sent.contains(clipVal.toUtf8()),
                "Mode 0 (Default): Alt+Right-Click opens app menu even if Alt released before mouse button");

    // 3. Mode 1 (ETM_AppPassthrough)
    term.setTuiMouseRightClickMode(QKxTermItem::ETM_AppPassthrough);
    sent.clear();
    term.triggerPress(Qt::RightButton, QPoint(50, 40));
    term.triggerRelease(Qt::RightButton, QPoint(50, 40));
    ok &= check(sent.contains("\033[<2;") && sent.contains("M") && sent.contains("m"),
                "Mode 1 (AppPassthrough): Right-Click sends SGR button=2 to TUI app");

    sent.clear();
    term.triggerPress(Qt::MiddleButton, QPoint(50, 40));
    term.triggerRelease(Qt::MiddleButton, QPoint(50, 40));
    ok &= check(sent == clipVal.toUtf8(),
                "Mode 1 (AppPassthrough): Middle-Click pastes clipboard immediately");

    // 4. Mode 2 (ETM_RightSinglePasteDoubleApp)
    term.setTuiMouseRightClickMode(QKxTermItem::ETM_RightSinglePasteDoubleApp);
    sent.clear();
    term.triggerPress(Qt::RightButton, QPoint(50, 40));
    term.triggerRelease(Qt::RightButton, QPoint(50, 40));
    ok &= check(sent.isEmpty(), "Mode 2 (SinglePaste/DoubleApp): Single Right-Click waits before pasting");
    waitMs(450);
    ok &= check(sent == clipVal.toUtf8(), "Mode 2 (SinglePaste/DoubleApp): Single Right-Click pastes after timeout");

    sent.clear();
    term.triggerPress(Qt::RightButton, QPoint(50, 40));
    term.triggerRelease(Qt::RightButton, QPoint(50, 40));
    waitMs(60);
    term.triggerDoubleClick(Qt::RightButton, QPoint(50, 40));
    term.triggerRelease(Qt::RightButton, QPoint(50, 40));
    waitMs(450);
    ok &= check(sent.contains("\033[<2;") && sent.contains("M") && sent.contains("m") && !sent.contains(clipVal.toUtf8()),
                "Mode 2 (SinglePaste/DoubleApp): Double Right-Click cancels paste and sends SGR button=2 to TUI app");

    // 5. Chained OSC 10/11/12 dynamic color query
    sent.clear();
    term.parse("\033]10;?;?;?\007");
    ok &= check(sent.contains("\033]10;rgb:") && sent.contains("\033]11;rgb:") && sent.contains("\033]12;rgb:"),
                "Chained OSC 10;?;?;? responds with OSC 10, 11, and 12 colors");
    QByteArray prevColors = sent;

    // 6. Failed loadColorSchema preserves previous color schema
    term.loadColorSchema(QStringLiteral("C:/nonexistent/does_not_exist.theme"));
    sent.clear();
    term.parse("\033]10;?;?;?\007");
    ok &= check(sent == prevColors,
                "Failed loadColorSchema preserves previous valid color schema");

    return ok ? 0 : 1;
}
