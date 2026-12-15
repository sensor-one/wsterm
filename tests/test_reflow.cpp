#include <QApplication>
#include <QDebug>
#include <QDir>
#include <QFontMetricsF>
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

// DPI-independent resize helper that converges to exact terminal column/row counts.
static bool resizeToExactGrid(QKxTermItem &term, QApplication &app, int targetCols, int targetRows)
{
    QFontMetricsF fm(term.terminalFont());
    double cw = qMax(4.0, fm.horizontalAdvance(QLatin1Char('M')));
    double ch = qMax(8.0, fm.height());
    int w = qRound(targetCols * cw) + 24;
    int h = qRound(targetRows * ch) + 24;
    for (int iter = 0; iter < 12; ++iter) {
        term.resize(w, h);
        app.processEvents();
        QSize sz = term.termSize();
        if (sz.width() == targetCols && sz.height() == targetRows) {
            return true;
        }
        if (sz.width() != targetCols) {
            double estCw = (sz.width() > 0) ? (double(w) / sz.width()) : cw;
            w += qRound((targetCols - sz.width()) * estCw);
            if (sz.width() < targetCols && w <= term.width()) w += 2;
            if (sz.width() > targetCols && w >= term.width()) w -= 2;
            w = qMax(40, w);
        }
        if (sz.height() != targetRows) {
            double estCh = (sz.height() > 0) ? (double(h) / sz.height()) : ch;
            h += qRound((targetRows - sz.height()) * estCh);
            if (sz.height() < targetRows && h <= term.height()) h += 2;
            if (sz.height() > targetRows && h >= term.height()) h -= 2;
            h = qMax(40, h);
        }
    }
    return term.termSize().width() == targetCols;
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    const QString root = repoRoot();

    QKxTermItem term;
    term.loadColorSchema(root + QStringLiteral("/private/themes/Ubuntu.theme"));
    term.loadKeyTranslator(root + QStringLiteral("/private/keytabs/default.keytab"));
    term.setTerminalFont(QStringLiteral("Consolas"), 12);
    term.show();
    resizeToExactGrid(term, app, 88, 16);
    term.clearAll();
    app.processEvents();

    const QSize szInit = term.termSize();
    const QSize initWidgetSize = term.size();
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

    // Zoom in strongly so columns drop well below 45 across all DPI / font engines
    term.zoomIn(8);
    app.processEvents();
    while (term.termSize().width() > 42 && term.fontSize() < 48) {
        term.zoomIn(2);
        app.processEvents();
    }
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
    term.resize(qMax(120, initWidgetSize.width() / 3), initWidgetSize.height());
    app.processEvents();
    const QSize szNarrow = term.termSize();
    const QString textNarrow = term.copyAllText();
    ok &= check(szNarrow.width() >= 10 && szNarrow.width() < szZoomed.width(), "Narrow resize dropped columns further (>=10)");
    ok &= check(textNarrow.contains(longCjk), "Extreme narrow resize preserves CJK characters intact");
    ok &= check(textNarrow.contains(longAscii), "Extreme narrow resize preserves ASCII line intact");

    // Restore size and reset zoom -> verify lines unwrap back
    term.resetZoom();
    term.resize(initWidgetSize);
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

    // Regression #3: Shrinking 80 -> 40 cols with 40 chars on line must preserve CS_WrapNext (at_phantom)
    // so typing '!' appends on next row instead of overwriting the last character 'B'.
    {
        term.resetZoom();
        ok &= check(resizeToExactGrid(term, app, 80, 16), "Regression #3 setup: resized to 80x16");
        term.clearAll();
        app.processEvents();
        QByteArray line40(39, 'A');
        line40.append('B');
        term.parse(line40);
        app.processEvents();

        ok &= check(resizeToExactGrid(term, app, 40, 16), "Regression #3: resized to 40x16");
        term.parse("!");
        app.processEvents();

        QString all = term.copyAllText();
        QString expected = QString::fromLatin1(line40) + QLatin1Char('!');
        ok &= check(all.contains(expected), "Regression #3: typing '!' after shrinking 40-char line to 40 cols appends '...AAAB!' without overwriting 'B'");
    }

    // Regression #5 & P1-2: Resizing while inside altscreen (e.g. vim) must reflow and preserve saved cursor
    // INCLUDING exact column multiples (40, 80) where at_phantom=1 must NOT be cleared by CSI ?1049l cancel_phantom.
    {
        const int testLens[] = {39, 40, 41, 42, 80};
        for (int len : testLens) {
            term.resetZoom();
            ok &= check(resizeToExactGrid(term, app, 80, 16), "Regression #5/P1-2 setup: resized to 80x16");
            term.clearAll();
            app.processEvents();
            QByteArray primaryLine(len - 2, 'X');
            primaryLine.append("BZ");
            term.parse(primaryLine);
            term.parse("\033[?1049h\033[HVIM_ALT_SCREEN");
            app.processEvents();

            ok &= check(resizeToExactGrid(term, app, 40, 16), "Regression #5/P1-2: resized in altscreen to 40x16");
            term.parse("\033[?1049l");
            term.parse("!");
            app.processEvents();

            QString all = term.copyAllText();
            QString expected = QString::fromLatin1(primaryLine) + QLatin1Char('!');
            QByteArray desc = QByteArray("Regression #5/P1-2 (len=") + QByteArray::number(len)
                + "): exiting altscreen after shrink preserves '...BZ!' without overwriting 'Z'";
            ok &= check(all.contains(expected), desc.constData());
        }
    }

    // Regression #6: Reflow with scrollback history present must use history-offset screen rows for libvterm lineinfo
    // so continuing to type on a wrapped line preserves its continuation flag instead of splitting it.
    {
        term.resetZoom();
        ok &= check(resizeToExactGrid(term, app, 80, 16), "Regression #6 setup: resized to 80x16");
        term.clearAll();
        app.processEvents();
        QByteArray histFeed;
        for (int i = 0; i < 35; ++i) {
            histFeed += QByteArray("HISTORY_LINE_") + QByteArray::number(i) + "\r\n";
        }
        QByteArray line45(44, 'Q');
        line45.append('R');
        histFeed += line45;
        term.parse(histFeed);
        app.processEvents();

        ok &= check(resizeToExactGrid(term, app, 40, 16), "Regression #6: resized with 35 history lines to 40x16");
        term.parse("Z");
        app.processEvents();

        QString all = term.copyAllText();
        QString expected = QString::fromLatin1(line45) + QLatin1Char('Z');
        ok &= check(all.contains(expected), "Regression #6: logical wrapped line stays contiguous after resize with scrollback history");
    }

    return ok ? 0 : 1;
}
