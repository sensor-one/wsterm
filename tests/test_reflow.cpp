#include <QApplication>
#include <QDebug>
#include <QDir>
#include <QSize>
#include <iostream>

#include "qkxtermitem.h"

static QString repoRoot()
{
    QByteArray env = qgetenv("FOSTERM_REPO_ROOT");
    if (!env.isEmpty()) {
        return QDir::fromNativeSeparators(QString::fromLocal8Bit(env));
    }
    return QDir::cleanPath(QCoreApplication::applicationDirPath() + QStringLiteral("/.."));
}

static bool check(bool cond, const char *msg)
{
    if (!cond) {
        std::cerr << "FAIL: " << msg << std::endl;
        return false;
    }
    std::cout << "PASS: " << msg << std::endl;
    return true;
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    const QString root = repoRoot();

    QKxTermItem term;
    term.loadColorSchema(root + QStringLiteral("/private/themes/Ubuntu.theme"));
    term.loadKeyTranslator(root + QStringLiteral("/private/keytabs/default.keytab"));
    term.setTerminalFont(QStringLiteral("Consolas"), 12);
    term.resize(960, 360);
    term.show();
    app.processEvents();
    term.clearAll();
    app.processEvents();

    const QSize szInit = term.termSize();
    std::cout << "Initial termSize: " << szInit.width() << "x" << szInit.height()
              << " fontPt=" << term.fontSize() << std::endl;

    const QString longAscii = QStringLiteral("ABCDEFGHIJ0123456789abcdefghij0123456789KLMNOPQRST0123456789klmnopqrst");
    const QString longCjk = QString::fromUtf8("你好世界测试终端放大自动换行重排功能是否完全正常工作");
    const QString prompt = QStringLiteral("PS C:\\Users\\smy> ");

    QByteArray feed;
    feed += longAscii.toUtf8() + "\r\n";
    feed += longCjk.toUtf8() + "\r\n";
    feed += "\033[32mCOLOR_LINE_0123456789_ABCDEFGHIJKLMNOPQRSTUVWXYZ_END\033[0m\r\n";
    feed += prompt.toUtf8() + "\033[K";
    term.parse(feed);
    app.processEvents();

    const QString textBefore = term.copyAllText();

    bool ok = true;
    ok &= check(textBefore.contains(longAscii), "Initial buffer contains full ASCII line");
    ok &= check(textBefore.contains(longCjk), "Initial buffer contains full CJK line");
    ok &= check(textBefore.contains("COLOR_LINE_0123456789_ABCDEFGHIJKLMNOPQRSTUVWXYZ_END"), "Initial buffer contains colored line");

    // Zoom in strongly so columns drop well below 60
    term.zoomIn(8);
    app.processEvents();
    const QSize szZoomed = term.termSize();
    const QSize viewZoomed = term.termViewSize();
    const QString textZoomed = term.copyAllText();
    std::cout << "After zoomIn(8): termSize=" << szZoomed.width() << "x" << szZoomed.height()
              << " fontPt=" << term.fontSize()
              << " viewSize=" << viewZoomed.width() << "x" << viewZoomed.height() << std::endl;

    ok &= check(szZoomed.width() < 60, "Zoomed columns dropped below old 60-col clamp");
    ok &= check(szZoomed.width() < szInit.width(), "Zoomed columns narrower than initial");
    ok &= check(textZoomed.contains(longAscii), "Reflowed narrow buffer preserves full logical ASCII line (wrap flags intact)");
    ok &= check(textZoomed.contains(longCjk), "Reflowed narrow buffer preserves full logical CJK line without corruption or extra spaces");
    ok &= check(textZoomed.contains("COLOR_LINE_0123456789_ABCDEFGHIJKLMNOPQRSTUVWXYZ_END"), "Reflowed narrow buffer preserves colored line");
    ok &= check(textZoomed.contains("PS C:\\Users\\smy>"), "Reflowed narrow buffer preserves prompt");

    int wrappedRows = 0;
    for (int y = 0; y < viewZoomed.height(); ++y) {
        QString rowTxt = term.plainText(QPoint(0, y), QPoint(szZoomed.width() - 1, y)).trimmed();
        if (!rowTxt.isEmpty()) {
            wrappedRows++;
        }
    }
    ok &= check(wrappedRows >= 6, "Long lines actually wrapped onto multiple physical rows when zoomed in");

    // Extreme narrow width for CJK boundary safety
    term.resize(320, 360);
    app.processEvents();
    const QSize szNarrow = term.termSize();
    const QString textNarrow = term.copyAllText();
    ok &= check(szNarrow.width() >= 10 && szNarrow.width() < szZoomed.width(), "Narrow resize dropped columns further (>=10)");
    ok &= check(textNarrow.contains(longCjk), "Extreme narrow resize preserves CJK characters intact");
    ok &= check(textNarrow.contains(longAscii), "Extreme narrow resize preserves ASCII line intact");

    // Restore size and reset zoom -> verify lines unwrap back
    term.resize(960, 360);
    term.resetZoom();
    app.processEvents();
    const QSize szRestored = term.termSize();
    const QSize viewRestored = term.termViewSize();
    const QString textRestored = term.copyAllText();
    int restoredRows = 0;
    for (int y = 0; y < viewRestored.height(); ++y) {
        QString rowTxt = term.plainText(QPoint(0, y), QPoint(szRestored.width() - 1, y)).trimmed();
        if (!rowTxt.isEmpty()) {
            restoredRows++;
        }
    }
    ok &= check(restoredRows < wrappedRows, "Zooming back out unwrapped lines back to fewer physical rows");
    ok &= check(restoredRows == 4, "Restored to 4 logical/physical lines");
    ok &= check(textRestored.contains(longAscii), "Restored buffer preserves full ASCII line");
    ok &= check(textRestored.contains(longCjk), "Restored buffer preserves full CJK line");

    // Alternate screen zoom preserves normal screen content
    term.parse("\033[?1049h\033[HALT_SCREEN_CONTENT");
    app.processEvents();
    term.zoomIn(4);
    app.processEvents();
    term.parse("\033[?1049l");
    term.resetZoom();
    app.processEvents();
    const QString textAfterAlt = term.copyAllText();
    ok &= check(textAfterAlt.contains(longAscii) && textAfterAlt.contains(longCjk), "Alternate screen zoom preserves normal screen content");

    return ok ? 0 : 1;
}
