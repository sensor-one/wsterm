#include <QApplication>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTextCodec>
#include <cstdio>

#include "qkxtermitem.h"
#include "qwocommanddispatch.h"
#include "qwocommandhistory.h"

static int g_pass = 0;
static int g_fail = 0;

static void check(bool cond, const char *desc)
{
    if(cond) {
        g_pass++;
    }else{
        g_fail++;
        std::fprintf(stderr, "FAIL: %s\n", desc);
    }
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);

    // 1. Regression #7: Session log stateful QTextDecoder across split UTF-8 and GBK packets
    {
        QTemporaryDir tmpDir;
        check(tmpDir.isValid(), "Temporary directory created for session log test");
        const QString utf8Log = tmpDir.filePath("split_utf8.log");

        QKxTermItem term;
        term.resize(800, 300);
        term.setTextCodec("UTF-8");
        term.setHistoryFile(utf8Log);

        // "中文测试" split byte-by-byte across multiple packets
        const QByteArray utf8Bytes = QString::fromUtf8("中文测试\r\n").toUtf8();
        for(int i = 0; i < utf8Bytes.size(); ++i) {
            term.parse(utf8Bytes.mid(i, 1));
        }
        term.stopHistoryFile();

        QFile f(utf8Log);
        check(f.open(QIODevice::ReadOnly), "UTF-8 session log readable");
        const QString content = QString::fromUtf8(f.readAll());
        f.close();
        check(content.contains(QString::fromUtf8("中文测试")),
              "Split-packet UTF-8 Chinese logged cleanly without mojibake");
        check(!content.contains(QChar(0xFFFD)),
              "Split-packet UTF-8 session log contains zero replacement chars");

        // Regression P2-2: Calling setTextCodec("UTF-8") redundantly mid-character must NOT break decoder state
        {
            const QString sameCodecLog = tmpDir.filePath("same_codec_utf8.log");
            term.setTextCodec("UTF-8");
            term.setHistoryFile(sameCodecLog);
            const QByteArray zhong = QString::fromUtf8("中").toUtf8(); // 3 bytes: E4 B8 AD
            term.parse(zhong.left(1));
            term.setTextCodec("UTF-8"); // redundant re-apply of identical codec
            term.parse(zhong.mid(1) + "\r\n");
            term.stopHistoryFile();

            QFile fs(sameCodecLog);
            check(fs.open(QIODevice::ReadOnly), "Redundant same-codec log readable");
            const QString sameContent = QString::fromUtf8(fs.readAll());
            fs.close();
            check(sameContent.contains(QString::fromUtf8("中")),
                  "Redundant setTextCodec(UTF-8) mid-character preserves UTF-8 log decoding");
            check(!sameContent.contains(QChar(0xFFFD)),
                  "Redundant setTextCodec(UTF-8) produces zero replacement chars");
        }

        // Also test GBK split-packet logging
        if(QTextCodec *gbk = QTextCodec::codecForName("GBK")) {
            const QString gbkLog = tmpDir.filePath("split_gbk.log");
            term.setTextCodec("GBK");
            term.setHistoryFile(gbkLog);
            const QByteArray gbkBytes = gbk->fromUnicode(QString::fromUtf8("汉字分包\r\n"));
            for(int i = 0; i < gbkBytes.size(); ++i) {
                term.parse(gbkBytes.mid(i, 1));
            }
            term.stopHistoryFile();

            QFile fg(gbkLog);
            check(fg.open(QIODevice::ReadOnly), "GBK session log readable");
            const QString gbkContent = QString::fromUtf8(fg.readAll());
            fg.close();
            check(gbkContent.contains(QString::fromUtf8("汉字分包")),
                  "Split-packet GBK Chinese logged cleanly without mojibake");
            check(!gbkContent.contains(QChar(0xFFFD)),
                  "Split-packet GBK session log contains zero replacement chars");
        }
    }

    // 2. Regression #8: OSC 99 multipart notification cumulative size cap (64 KB)
    {
        QKxTermItem term;
        term.resize(800, 300);
        QString gotTitle;
        QString gotBody;
        int notifCount = 0;
        QObject::connect(&term, &QKxTermItem::desktopNotification, [&](const QString &t, const QString &b) {
            gotTitle = t;
            gotBody = b;
            notifCount++;
        });

        // Send 20 fragments of 8 KB each (= 160 KB total) with d=0, then finish with d=1
        const QByteArray chunk8k(8192, 'A');
        term.parse("\033]99;i=flood:d=0:p=title;BigTitle\007");
        for(int i = 0; i < 20; ++i) {
            QByteArray osc = "\033]99;i=flood:d=0:p=body;" + chunk8k + "\007";
            term.parse(osc);
        }
        term.parse("\033]99;i=flood:d=1:p=body;TAIL\007");

        check(notifCount == 1, "OSC 99 flood still emits final notification once");
        check(gotTitle == QStringLiteral("BigTitle"), "OSC 99 title preserved under cap");
        check(gotTitle.size() + gotBody.size() <= 64 * 1024,
              "OSC 99 cumulative title+body size strictly capped at 64 KB");
    }

    // 3. Regression P2-4: DECCKM (ESC[?1h) on main screen must NOT disable output highlighting;
    //    only true alt-screen (ESC[?1049h) disables highlighting.
    {
        QKxTermItem term;
        term.resize(800, 300);
        term.setOutputHighlightEnabled(true);
        term.parse("\033[?1hERROR on main screen with DECCKM\r\n");
        check(term.appMode(), "DECCKM sets appMode()");
        check(!term.isAltScreen(), "DECCKM does NOT set isAltScreen()");
        term.parse("\033[?1049h");
        check(term.isAltScreen(), "ESC[?1049h enters alt-screen");
        term.parse("\033[?1049l");
        check(!term.isAltScreen(), "ESC[?1049l leaves alt-screen");
    }

    // 4. Regression P1-1: Multi-pane tab routing prefers tab's own lastFocusWidget over floating global focus
    //    and refuses to guess terms.first() when multi-pane focus is ambiguous.
    {
        int paneA = 1, paneB = 2, floatingC = 3;
        QList<int*> tabPanes;
        tabPanes << &paneA << &paneB;

        // Tab remembers B, global remembers floating C -> MUST route to B (NOT A!)
        int *picked1 = WoCommandDispatch::resolveSinglePaneTarget(tabPanes, &paneB, &floatingC);
        check(picked1 == &paneB, "P1-1: split tab remembers B even when global focus moved to floating C");

        // Tab has no recorded focus and global is floating C -> MUST return nullptr (never blindly pick A!)
        int *picked2 = WoCommandDispatch::resolveSinglePaneTarget(tabPanes, static_cast<int*>(nullptr), &floatingC);
        check(picked2 == nullptr, "P1-1: ambiguous multi-pane tab returns nullptr instead of guessing pane A");

        // Single-pane tab is always unambiguous
        QList<int*> singleTab;
        singleTab << &paneA;
        int *picked3 = WoCommandDispatch::resolveSinglePaneTarget(singleTab, static_cast<int*>(nullptr), &floatingC);
        check(picked3 == &paneA, "P1-1: single-pane tab resolves unambiguously to its only pane");
    }

    // 5. Regression P2-2: Command input encoding honors each terminal's textCodec (UTF-8 vs GBK)
    {
        const QString zh = QString::fromUtf8("\xE4\xB8\xAD\xE6\x96\x87\r"); // "中文\r"
        const QByteArray utf8Bytes = WoCommandDispatch::encodeForCodec(zh, QStringLiteral("UTF-8"));
        check(utf8Bytes == QByteArray("\xE4\xB8\xAD\xE6\x96\x87\r", 7),
              "P2-2: UTF-8 terminal receives UTF-8 bytes");
        if(QTextCodec::codecForName("GBK") != nullptr) {
            const QByteArray gbkBytes = WoCommandDispatch::encodeForCodec(zh, QStringLiteral("GBK"));
            check(gbkBytes == QByteArray("\xD6\xD0\xCE\xC4\r", 5),
                  "P2-2: GBK terminal receives GBK bytes (D6 D0 CE C4 0D)");
        }
    }

    // 6. Regression P2-3: Unified RDP defaults match between settings UI and native/fallback RDP
    {
        const QVariantMap rdp = WoCommandDispatch::defaultRdpSettings();
        check(rdp.value("colorDepth").toInt() == 32, "P2-3: unified RDP colorDepth default is 32-bit");
        check(rdp.value("noSmartResize").toBool() == false, "P2-3: unified RDP smart resize default is enabled");
        check(rdp.value("noFontSmooth").toBool() == false, "P2-3: unified RDP font smooth default is enabled");
    }

    // 7. Command Input Window helpers: Hex parser, escape unescaping, line endings & line-by-line chunking
    {
        QByteArray hexOut;
        QString hexErr;
        check(WoCommandDispatch::parseHexString("AA 55 01 0D 0A", &hexOut, &hexErr)
                  && hexOut == QByteArray("\xAA\x55\x01\x0D\x0A", 5),
              "parseHexString parses spaced hex bytes");
        check(WoCommandDispatch::parseHexString("0x03,0x1b:5b-41", &hexOut, &hexErr)
                  && hexOut == QByteArray("\x03\x1B\x5B\x41", 4),
              "parseHexString accepts 0x prefix and common separators");
        check(!WoCommandDispatch::parseHexString("A", &hexOut, &hexErr),
              "parseHexString rejects odd hex digit count");
        check(!WoCommandDispatch::parseHexString("GG 01", &hexOut, &hexErr),
              "parseHexString rejects invalid hex character");

        check(WoCommandDispatch::unescapeCommandText("echo hi\\r\\n\\t\\x03\\e\\\\")
                  == QString::fromLatin1("echo hi\r\n\t\x03\x1B\\"),
              "unescapeCommandText handles \\r, \\n, \\t, \\xHH, \\e, \\\\");
        check(WoCommandDispatch::unescapeCommandText("a\\xAAb") == QString::fromLatin1("a\\xAAb"),
              "unescapeCommandText leaves non-ASCII \\xHH (>= 0x80) untouched");

        QStringList chunks = WoCommandDispatch::prepareCommandChunks(
            "ls -la\npwd\n", true, QStringLiteral("crlf"), false, true);
        check(chunks.size() == 2 && chunks.at(0) == "ls -la\r\n" && chunks.at(1) == "pwd\r\n",
              "prepareCommandChunks splits multi-line input with CRLF without duplicate trailing enter");

        QStringList single = WoCommandDispatch::prepareCommandChunks(
            "a\nb", false, QStringLiteral("lf"), false, false);
        check(single.size() == 1 && single.at(0) == "a\nb",
              "prepareCommandChunks combines lines with LF and honors appendEnter=false");
    }

    // 8. Terminal Auto-Completion history helpers: prompt stripping, password/secret filtering, ranking
    {
        bool leadSpace = false;
        check(WoCommandHistoryUtil::extractTypedCommand("root@srv:/var/log# docker ", &leadSpace) == "docker "
                  && !leadSpace,
              "extractTypedCommand strips classic prompt and preserves trailing space");
        check(WoCommandHistoryUtil::extractTypedCommand("[root@rocky9 home]# systemctl status nginx", &leadSpace)
                  == "systemctl status nginx" && !leadSpace,
              "extractTypedCommand handles Rocky bracket prompt");
        check(WoCommandHistoryUtil::extractTypedCommand(
                  QString::fromUtf8("\xEE\x82\xB6\xEF\x85\xBC skdong \xEE\x82\xB0 ~ \xEE\x82\xB4 > git status"), &leadSpace)
                  == "git status" && !leadSpace,
              "extractTypedCommand handles Starship Powerline prompt");
        check(WoCommandHistoryUtil::extractTypedCommand("root@srv:~#  secret cmd", &leadSpace) == " secret cmd"
                  && leadSpace,
              "extractTypedCommand detects bash ignorespace leading space");
        check(WoCommandHistoryUtil::extractTypedCommand("[sudo] password for root: ", &leadSpace).isEmpty(),
              "extractTypedCommand rejects sudo password prompt");

        check(WoCommandHistoryUtil::isSensitiveOrIgnoredCommand("y"),
              "isSensitiveOrIgnoredCommand ignores single-character input");
        check(WoCommandHistoryUtil::isSensitiveOrIgnoredCommand("export DB_PASSWORD=12345"),
              "isSensitiveOrIgnoredCommand filters PASSWORD= assignments");
        check(WoCommandHistoryUtil::isSensitiveOrIgnoredCommand("mysql -uroot -pSecret123"),
              "isSensitiveOrIgnoredCommand filters mysql inline -p password");
        check(!WoCommandHistoryUtil::isSensitiveOrIgnoredCommand("docker ps -a"),
              "isSensitiveOrIgnoredCommand accepts normal commands");

        QList<WoCommandHistoryEntry> entries;
        WoCommandHistoryEntry e1;
        e1.command = QStringLiteral("docker logs -f app");
        e1.count = 3;
        e1.lastUsed = 1000;
        e1.sessions << QStringLiteral("prod-1");
        WoCommandHistoryEntry e2;
        e2.command = QStringLiteral("docker ps -a");
        e2.count = 20;
        e2.lastUsed = 1000;
        e2.sessions << QStringLiteral("other-host");
        WoCommandHistoryEntry e3;
        e3.command = QStringLiteral("docker");
        e3.count = 50;
        e3.lastUsed = 1000;
        e3.sessions << QStringLiteral("prod-1");
        entries << e1 << e2 << e3;
        QList<WoCommandSuggestion> sugs = WoCommandHistoryUtil::filterAndRankSuggestions(
            entries, "docker", "prod-1", 1000, 8);
        check(sugs.size() == 2
                  && sugs.at(0).command == "docker logs -f app" && sugs.at(0).fromCurrentSession
                  && sugs.at(1).command == "docker ps -a" && !sugs.at(1).fromCurrentSession,
              "filterAndRankSuggestions prioritizes current session and skips exact-length match");

        // Primary-screen cursor split helper
        QKxTermItem term;
        term.resize(800, 400);
        term.parse("\033[2J\033[Hroot@box:~# docker ps");
        QString before, after;
        check(term.currentCursorLineParts(&before, &after)
                  && before == "root@box:~# docker ps" && after.isEmpty(),
              "currentCursorLineParts splits primary screen line at cursor");
        term.parse("\033[3D"); // move cursor left 3 cols ("ps" + space)
        check(term.currentCursorLineParts(&before, &after)
                  && before == "root@box:~# docker" && after == " ps",
              "currentCursorLineParts detects non-empty text after cursor");
    }

    std::printf("test_audit_fixes: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
