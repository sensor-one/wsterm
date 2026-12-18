#include <QApplication>
#include <QClipboard>
#include <QDir>
#include <QFocusEvent>
#include <QKeyEvent>
#include <QTextCodec>
#include <iostream>
#include "qkxtermitem.h"

class ProbeTermItem : public QKxTermItem {
public:
    using QKxTermItem::QKxTermItem;
    void triggerFocusIn() {
        QFocusEvent ev(QEvent::FocusIn);
        focusInEvent(&ev);
    }
    void triggerFocusOut() {
        QFocusEvent ev(QEvent::FocusOut);
        focusOutEvent(&ev);
    }
    void triggerKey(int key, Qt::KeyboardModifiers mods = Qt::NoModifier) {
        QKeyEvent ev(QEvent::KeyPress, key, mods);
        keyPressEvent(&ev);
    }
    void triggerKeyRelease(int key, Qt::KeyboardModifiers mods = Qt::NoModifier) {
        QKeyEvent ev(QEvent::KeyRelease, key, mods);
        keyReleaseEvent(&ev);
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

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    const QString root = repoRoot();

    ProbeTermItem term;
    term.loadColorSchema(root + QStringLiteral("/private/themes/Catppuccin Mocha.theme"));
    term.loadKeyTranslator(root + QStringLiteral("/private/keytabs/default.keytab"));
    term.setTerminalFont(QStringLiteral("Consolas"), 12);
    term.resize(960, 400);
    term.show();
    app.processEvents();

    QByteArray sent;
    QObject::connect(&term, &QKxTermItem::sendData, [&](const QByteArray &b) {
        sent += b;
    });

    bool ok = true;

    // 1. Modern AI Agent startup sequences (DECRQM, DECSCUSR, Kitty keyboard, Secondary DA, XTVERSION, Colon SGR)
    term.clearAll();
    sent.clear();
    term.parse(
        "START|"
        "\033[?2026$p"           // DECRQM sync output
        "\033[?2004$p"           // DECRQM bracketed paste
        "\033[?1004$p"           // DECRQM focus reporting
        "\033[?2027$p"           // DECRQM grapheme clusters (unknown -> $y 0, no leak)
        "\033[2 q"               // DECSCUSR block cursor
        "\033[6 q"               // DECSCUSR bar cursor
        "\033[>1u"               // Kitty keyboard push
        "\033[=5;1u"             // Kitty keyboard set
        "\033[?u"                // Kitty keyboard query (MUST NOT trigger DECRC!)
        "\033[<u"                // Kitty keyboard pop
        "\033[>0c"               // Secondary DA
        "\033[>0q"               // XTVERSION
        "\033[>4;2m"             // modifyOtherKeys
        "\033[4:3m"              // curly underline (colon SGR)
        "\033[38:2::255:128:64m" // ISO-8613-3 truecolor (colon SGR)
        "\033[58:2::0:255:0m"    // underline color (colon SGR)
        "\033[2m"                // dim / faint
        "\033[9m"                // strikethrough
        "CLEAN"
        "\033[0m"
        "|END"
    );
    app.processEvents();
    QString text1 = term.copyAllText().trimmed();
    ok &= check(text1 == QStringLiteral("START|CLEAN|END"),
                "Modern AI Agent CSI sequences produce ZERO leaked characters or cursor jumps");
    ok &= check(sent.contains("\033[?2026;2$y"),
                "DECRQM ?2026$p responds with valid DECRPM (?2026;2$y)");
    ok &= check(sent.contains("\033[?2004;2$y"),
                "DECRQM ?2004$p responds with valid DECRPM (?2004;2$y)");
    ok &= check(sent.contains("\033[?2027;0$y"),
                "DECRQM ?2027$p responds cleanly as unrecognized (?2027;0$y)");
    ok &= check(sent.contains("\033[>"),
                "Secondary DA (CSI > 0 c) responds cleanly");
    ok &= check(sent.contains("\033P>|libvterm"),
                "XTVERSION (CSI > 0 q) responds cleanly");

    // 2. UTF-32 Emoji + Combining Marks + CJK + Box Drawing + Byte-by-byte UTF-8 streaming
    term.clearAll();
    const QString richLine = QString::fromUtf8("┌─ 🤖 AI Agent ✨ 中文测试 🔧 📁 e\u0301 ─┐");
    QByteArray utf8Bytes = richLine.toUtf8();
    for (int i = 0; i < utf8Bytes.size(); ++i) {
        term.parse(utf8Bytes.mid(i, 1));
    }
    app.processEvents();
    QString text2 = term.copyAllText().trimmed();
    ok &= check(text2 == richLine,
                "Byte-by-byte UTF-8 Emoji, combining mark, CJK & box-drawing round-trip intact");

    // 3. Synchronized Output (?2026h / ?2026l) & DECRQM ?2026$p -> 1 while active
    term.clearAll();
    sent.clear();
    term.parse("\033[?2026hSYNC_FRAME_1\033[?2026$p\033[?2026l");
    app.processEvents();
    ok &= check(term.copyAllText().trimmed() == QStringLiteral("SYNC_FRAME_1"),
                "Synchronized Output (?2026h/l) renders cleanly after end marker");
    ok &= check(sent.contains("\033[?2026;1$y"),
                "DECRQM ?2026$p reports active (?2026;1$y) inside sync block");

    // 4. Bracketed Paste (?2004h) + injection protection + Shift+Insert paste
    term.clearAll();
    sent.clear();
    term.parse("\033[?2004h");
    QGuiApplication::clipboard()->setText(QStringLiteral("line1\033[201~evil\nline2"));
    term.triggerKey(Qt::Key_Insert, Qt::ShiftModifier);
    ok &= check(sent.startsWith("\033[200~") && sent.endsWith("\033[201~")
                && sent.count("\033[201~") == 1 && sent.contains("line1evil"),
                "Shift+Insert triggers Bracketed Paste (?2004h) and strips embedded ESC[201~");
    term.setMultiLinePasteHandler([](const QString &text, QString &out, int &delay) {
        out = text;
        delay = 1000;
        return true;
    });
    sent.clear();
    term.tryToPaste();
    ok &= check(sent == "\033[200~line1evil\nline2\033[201~" && !term.isPacedPasteActive(),
                "Line delay preserves bracketed paste as one sanitized transaction");
    term.parse("\033[?2004l");
    sent.clear();
    QGuiApplication::clipboard()->setText("one\r\ntwo\n");
    term.tryToPaste();
    ok &= check(sent == "one\r" && term.isPacedPasteActive(), "Paced paste sends one CR per line");
    term.resetState();
    term.onPacedPasteTick();
    ok &= check(sent == "one\r" && !term.isPacedPasteActive(), "Reset drops pending lines");
    term.tryToPaste();
    QGuiApplication::clipboard()->setText("new");
    term.tryToPaste();
    term.onPacedPasteTick();
    ok &= check(sent == "one\rone\rnew" && !term.isPacedPasteActive(), "New paste cancels old lines");
    QGuiApplication::clipboard()->setText("one\ntwo\n");
    term.tryToPaste();
    term.setReadOnly(true);
    term.setReadOnly(false);
    ok &= check(!term.isPacedPasteActive(), "Read-only transition cancels pending paste");
    term.setMultiLinePasteHandler({});
    sent.clear();
    QGuiApplication::clipboard()->setText(QStringLiteral("SHIFT_INS_PLAIN"));
    term.triggerKey(Qt::Key_Insert, Qt::ShiftModifier | Qt::KeypadModifier);
    ok &= check(sent == "SHIFT_INS_PLAIN",
                "Numpad Shift+Insert pastes plain clipboard text when bracketed paste is off");

    // 5. Focus Reporting (?1004h)
    sent.clear();
    term.parse("\033[?1004h");
    term.triggerFocusIn();
    term.triggerFocusOut();
    ok &= check(sent == "\033[I\033[O",
                "Focus Reporting (?1004h) sends ESC[I on focus-in and ESC[O on focus-out");
    term.parse("\033[?1004l");

    // 6. Theme Queries: OSC 4, OSC 10/11/12 (single & chained), CSI ?996n (dark Catppuccin Mocha -> 1)
    sent.clear();
    term.parse("\033]4;1;?\007\033]10;?;?;?\007\033[?996n");
    ok &= check(sent.contains("\033]4;1;rgb:") && sent.contains("\033]10;rgb:")
                && sent.contains("\033]11;rgb:") && sent.contains("\033]12;rgb:")
                && sent.contains("\033[?997;1n"),
                "OSC 4, chained OSC 10/11/12, and CSI ?996n (dark theme) all respond properly");

    // 7. OSC 52 clipboard write (UTF-8 + Emoji) & '?' read security block
    QString clipExpected = QString::fromUtf8("复制测试 🤖 Codex/Agy");
    term.parse(QByteArray("\033]52;c;") + clipExpected.toUtf8().toBase64() + "\033\\");
    ok &= check(QGuiApplication::clipboard()->text() == clipExpected,
                "OSC 52 (ST terminator) copies UTF-8 + Emoji to clipboard via libvterm");
    sent.clear();
    term.parse("\033]52;c;?\007");
    ok &= check(sent.isEmpty(),
                "OSC 52 clipboard read query ('?') is securely blocked");

    // 8. Legacy GBK encoding split across byte boundaries
    term.clearAll();
    term.setTextCodec(QStringLiteral("GBK"));
    QTextCodec *gbk = QTextCodec::codecForName("GBK");
    if (gbk) {
        QString cn = QString::fromUtf8("华为思科设备中文回显测试");
        QByteArray gbkBytes = gbk->fromUnicode(cn);
        for (int i = 0; i < gbkBytes.size(); ++i) {
            term.parse(gbkBytes.mid(i, 1));
        }
        app.processEvents();
        ok &= check(term.copyAllText().trimmed() == cn,
                    "Legacy GBK encoding byte-by-byte streaming decodes Chinese cleanly");
    }
    term.setTextCodec(QStringLiteral("UTF-8"));

    // 9. ICH / DCH horizontal moveRect on same row with wide CJK chars
    term.clearAll();
    term.parse(QString::fromUtf8("A中文B").toUtf8());
    term.parse("\033[1;2H\033[2@");
    app.processEvents();
    QString ichText = term.copyAllText().trimmed();
    ok &= check(ichText == QString::fromUtf8("A  中文B"),
                "ICH (CSI 2 @) shifts wide CJK characters cleanly on same row without aliasing");
    term.parse("\033[1;4H\033[1P");
    app.processEvents();
    QString dchText = term.copyAllText().trimmed();
    ok &= check(dchText.contains(QString::fromUtf8("文B")) && !dchText.contains(QString::fromUtf8("中")),
                "DCH (CSI 1 P) cutting wide CJK boundary leaves no orphan wide-char cell");

    // 10. RIS (ESC c) while in AltScreen + Synchronized Output (?2026h)
    term.clearAll();
    sent.clear();
    term.parse("\033[?1049h\033[?2026hALT_SCREEN_STUFF");
    term.parse("\033cAFTER_RIS\033[?2026$p");
    app.processEvents();
    ok &= check(!term.appMode() && term.copyAllText().trimmed() == QStringLiteral("AFTER_RIS")
                && sent.contains("\033[?2026;2$y"),
                "RIS (ESC c) from AltScreen + SyncOutput cleanly restores primary screen and resets ?2026");

    // 11. Kitty Keyboard Protocol push (>), query (?), set (=), pop (<) end-to-end
    term.clearAll();
    sent.clear();
    term.parse("\033[>1u\033[?u");
    ok &= check(sent == "\033[?1u",
                "Kitty keyboard push (CSI > 1 u) and query (CSI ? u) returns CSI ? 1 u");
    sent.clear();
    term.triggerKey(Qt::Key_C, Qt::ControlModifier);
    ok &= check(sent == "\033[99;5u",
                "Kitty keyboard active: Ctrl+C encodes as CSI 99;5 u");
    sent.clear();
    term.parse("\033[=5;1u\033[?u");
    ok &= check(sent == "\033[?5u",
                "Kitty keyboard set (CSI = 5;1 u) reaches fallback and updates flags to 5");
    sent.clear();
    term.parse("\033[<u\033[?u");
    ok &= check(sent == "\033[?0u",
                "Kitty keyboard pop (CSI < u) reaches fallback and restores flags to 0");
    sent.clear();
    term.triggerKey(Qt::Key_C, Qt::ControlModifier);
    ok &= check(sent == QByteArray("\x03", 1),
                "After Kitty pop, Ctrl+C returns to legacy 0x03 (does not stay stuck in CSI-u)");

    // 12. Kitty report-events (flags=3) + Ctrl+C copy shortcut press/release pairing
    term.setCopyShortcut(QKeySequence(Qt::CTRL | Qt::Key_C));
    term.clearSelection();
    term.parse("\033[>3u");
    sent.clear();
    term.triggerKey(Qt::Key_C, Qt::ControlModifier);
    term.triggerKeyRelease(Qt::Key_C, Qt::ControlModifier);
    ok &= check(sent == "\033[99;5u\033[99;5:3u",
                "Kitty flags=3 with Ctrl+C copy shortcut & empty selection pairs press and release events");
    term.parse("\033[<u");

    // 13. RIS (ESC c) clears main-screen Kitty keyboard stack and modifyOtherKeys
    term.parse("\033[>1u\033[>4;2m\033c");
    sent.clear();
    term.parse("\033[?u");
    term.triggerKey(Qt::Key_C, Qt::ControlModifier);
    ok &= check(sent == QByteArray("\033[?0u\x03", 6),
                "RIS (ESC c) clears main-screen Kitty keyboard stack and modifyOtherKeys");

    // 14. OSC 9, OSC 777, and multipart OSC 99 desktop notifications
    QStringList notifs;
    QObject::connect(&term, &QKxTermItem::desktopNotification, [&](const QString &t, const QString &b) {
        notifs.append(t + QLatin1Char('|') + b);
    });
    term.parse("\033]9;Build Done\007");
    term.parse("\033]777;notify;Agent;Task finished\033\\");
    term.parse("\033]99;i=job1:d=0:p=title;Codex\033\\\033]99;i=job1:d=1:p=body;All tests green\033\\");
    ok &= check(notifs.size() == 3
                && notifs.at(0) == QStringLiteral("|Build Done")
                && notifs.at(1) == QStringLiteral("Agent|Task finished")
                && notifs.at(2) == QStringLiteral("Codex|All tests green"),
                "OSC 9, OSC 777, and multipart OSC 99 desktop notifications emit accurately");

    return ok ? 0 : 1;
}
