#include <QApplication>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFontDatabase>
#include <QFontMetricsF>
#include <QImage>
#include <QTemporaryDir>
#include <QTextCodec>
#include <QTimer>
#include <cstdio>

#include "qkxtermitem.h"
#include "qwocommanddispatch.h"
#include "qwocommandhistory.h"
#include "qwocredentialvault.h"
#include "qwoglobal.h"
#include "qwowebbrowserwidget.h"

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

        // 9. Round-8 regression tests: P1-A autocomplete timing/prefix safety, P1-B line-by-line
        //    broadcast sequence completeness, P2-1 sensitive filter, P2-2 redirection & multiline history
        check(WoCommandHistoryUtil::extractTypedCommand("u@host:~$ echo ok > notes.txt", &leadSpace)
                  == "echo ok > notes.txt" && !leadSpace,
              "P2-2: extractTypedCommand does not mistake '>' redirection for shell prompt");
        check(WoCommandHistoryUtil::extractTypedCommand("[root@r home]# echo a > b.txt", &leadSpace)
                  == "echo a > b.txt" && !leadSpace,
              "P2-2: extractTypedCommand keeps redirection intact after bracket prompt");
        check(WoCommandHistoryUtil::extractTypedCommand("PS C:\\Users\\dev> echo hi > out.txt", &leadSpace)
                  == "echo hi > out.txt" && !leadSpace,
              "P2-2: extractTypedCommand stops at first PowerShell '>' before redirection");

        const QStringList histCr = WoCommandHistoryUtil::extractHistoryLinesFromDispatch("cd /tmp\rpwd\r");
        check(histCr.size() == 2 && histCr.at(0) == "cd /tmp" && histCr.at(1) == "pwd",
              "P2-2: extractHistoryLinesFromDispatch splits CR-delimited multiline commands separately");
        const QStringList histCrlf = WoCommandHistoryUtil::extractHistoryLinesFromDispatch("cd /tmp\r\n secret\r\npwd\r\n");
        check(histCrlf.size() == 2 && histCrlf.at(0) == "cd /tmp" && histCrlf.at(1) == "pwd",
              "P2-2: extractHistoryLinesFromDispatch respects ignorespace and CRLF lines");

        check(WoCommandHistoryUtil::isSensitiveOrIgnoredCommand("export TOKEN=demo-value"),
              "P2-1: isSensitiveOrIgnoredCommand filters export TOKEN=...");
        check(WoCommandHistoryUtil::isSensitiveOrIgnoredCommand("GITHUB_TOKEN=ghp_demo ./deploy.sh"),
              "P2-1: isSensitiveOrIgnoredCommand filters inline *_TOKEN=...");
        check(WoCommandHistoryUtil::isSensitiveOrIgnoredCommand("curl -H 'Authorization: Bearer demo' https://example.com"),
              "P2-1: isSensitiveOrIgnoredCommand filters Authorization header");
        check(WoCommandHistoryUtil::isSensitiveOrIgnoredCommand("git clone https://alice:secret@example.com/repo.git"),
              "P2-1: isSensitiveOrIgnoredCommand filters URL embedded credentials");
        check(!WoCommandHistoryUtil::isSensitiveOrIgnoredCommand("export PATH=/usr/local/bin:$PATH"),
              "P2-1: isSensitiveOrIgnoredCommand allows normal export PATH=...");
        check(!WoCommandHistoryUtil::isSensitiveOrIgnoredCommand("echo ok > notes.txt"),
              "P2-1: isSensitiveOrIgnoredCommand allows normal redirection commands");

        // P1-A: Autocomplete suffix validation refuses stale/pending/mismatched live lines
        bool acOk = false;
        const QString acSuffixOk = WoCommandHistoryUtil::computeAutoCompleteSuffix(
            "git status --short", "git ", "u@host:~$ git ", "", false, &acOk);
        check(acOk && acSuffixOk == "status --short",
              "P1-A: computeAutoCompleteSuffix returns exact suffix when live line matches popup prefix");
        WoCommandHistoryUtil::computeAutoCompleteSuffix(
            "git status --short", "git ", "u@host:~$ git ", "", true, &acOk);
        check(!acOk,
              "P1-A: computeAutoCompleteSuffix rejects acceptance while refresh/echo is pending");
        WoCommandHistoryUtil::computeAutoCompleteSuffix(
            "git status --short", "git ", "u@host:~$ git p", "", false, &acOk);
        check(!acOk,
              "P1-A: computeAutoCompleteSuffix never falls back to stale prefix when user typed non-matching char");
        WoCommandHistoryUtil::computeAutoCompleteSuffix(
            "git status --short", "git ", "u@host:~$ git s", "", false, &acOk);
        check(!acOk,
              "P1-A: computeAutoCompleteSuffix rejects when live prefix diverged from popup prefix");
        WoCommandHistoryUtil::computeAutoCompleteSuffix(
            "git status --short", "git ", "u@host:~$ git ", " --all", false, &acOk);
        check(!acOk,
              "P1-A: computeAutoCompleteSuffix rejects when non-empty text exists after cursor");

        // P1-1: Visible terminal must emit contentUpdated() on parse() and unicodeParse() so
        // autocomplete echo gating works while visible, whereas outputArrived() stays hidden-only.
        {
            QKxTermItem visTerm;
            visTerm.resize(800, 400);
            visTerm.show();
            QCoreApplication::processEvents();
            int contentUpdates = 0;
            int bgOutputs = 0;
            QObject::connect(&visTerm, &QKxTermItem::contentUpdated, [&]() { ++contentUpdates; });
            QObject::connect(&visTerm, &QKxTermItem::outputArrived, [&]() { ++bgOutputs; });

            visTerm.parse("u@host:~$ git ");
            visTerm.unicodeParse(QStringLiteral("st"));
            check(visTerm.isVisible() && contentUpdates == 2 && bgOutputs == 0,
                  "P1-1: visible QKxTermItem emits contentUpdated on parse/unicodeParse without firing hidden-only outputArrived");

            visTerm.hide();
            QCoreApplication::processEvents();
            visTerm.parse("a");
            check(!visTerm.isVisible() && contentUpdates == 3 && bgOutputs == 1,
                  "P1-1: hidden QKxTermItem emits both contentUpdated and background outputArrived");

            // Chunked / staggered echo consistency: typing "pu" fast before echo arrives must stay
            // awaitingEcho when only chunk "p" (or unrelated output) echoes back, and only release
            // once the live cursor line equals "git pu".
            visTerm.show();
            QCoreApplication::processEvents();
            visTerm.parse("\033[2J\033[Hu@host:~$ git ");
            WoCommandHistoryUtil::AutoCompleteEchoTracker tracker;
            QString b, a;
            bool got = visTerm.currentCursorLineParts(&b, &a);
            tracker.onLocalKey(b, a, got, false, QStringLiteral("p"));
            tracker.onLocalKey(b, a, got, false, QStringLiteral("u"));
            check(tracker.awaitingEcho && tracker.expectedCommand == "git pu",
                  "P1-1 chunked: tracker accumulates burst keys 'p'+'u' into expected 'git pu'");

            // Unrelated output arrives without echoing 'p' or 'u'
            visTerm.parse("\033[0m");
            got = visTerm.currentCursorLineParts(&b, &a);
            check(!tracker.onTerminalContentUpdated(b, a, got) && tracker.awaitingEcho,
                  "P1-1 chunked: unrelated output does not prematurely clear awaitingEcho");

            // First chunk 'p' echoes, 'u' is still in flight
            visTerm.parse("p");
            got = visTerm.currentCursorLineParts(&b, &a);
            check(!tracker.onTerminalContentUpdated(b, a, got) && tracker.awaitingEcho,
                  "P1-1 chunked: partial chunk 'p' keeps awaitingEcho=true until 'u' also echoes");
            check(tracker.commandForHistory(visTerm.currentCursorLineText()).isEmpty(),
                  "Enter before final echo does not record 'git p'");

            // Second chunk 'u' echoes -> now live screen matches 'git pu'
            visTerm.parse("u");
            got = visTerm.currentCursorLineParts(&b, &a);
            check(tracker.onTerminalContentUpdated(b, a, got) && !tracker.awaitingEcho,
                  "P1-1 chunked: final chunk 'u' matches expected command and releases awaitingEcho");
            check(tracker.commandForHistory(visTerm.currentCursorLineText()) == "git pu"
                  && tracker.commandForHistory("u@host:~$  git pu").isEmpty(),
                  "Confirmed history keeps the complete command and respects leading spaces");

            // Burst from empty prompt + Backspace: "git" then Backspace -> expected "gi"
            visTerm.parse("\033[2J\033[Hu@host:~$ ");
            tracker.reset();
            got = visTerm.currentCursorLineParts(&b, &a);
            tracker.onLocalKey(b, a, got, false, QStringLiteral("g"));
            tracker.onLocalKey(b, a, got, false, QStringLiteral("i"));
            tracker.onLocalKey(b, a, got, false, QStringLiteral("t"));
            tracker.onLocalKey(b, a, got, true, QString());
            check(tracker.awaitingEcho && tracker.expectedCommand == "gi",
                  "P1-1 chunked: burst from empty prompt + backspace computes expected 'gi'");

            visTerm.parse("git");
            got = visTerm.currentCursorLineParts(&b, &a);
            check(!tracker.onTerminalContentUpdated(b, a, got) && tracker.awaitingEcho,
                  "P1-1 chunked: screen showing 'git' before backspace echo keeps awaitingEcho=true");

            visTerm.parse("\b \b");
            got = visTerm.currentCursorLineParts(&b, &a);
            check(tracker.onTerminalContentUpdated(b, a, got) && !tracker.awaitingEcho,
                  "P1-1 chunked: after backspace echo live line matches 'gi' and releases awaitingEcho");

            tracker.reset();
            const QString prompt = QStringLiteral("u@host:~$ ");
            tracker.onLocalKey(prompt, {}, true, true, {});
            check(!tracker.awaitingEcho, "Backspace at empty prompt needs no echo");
            tracker.onLocalKey(prompt, {}, true, false, "g");
            tracker.onLocalKey(prompt, {}, true, false, "i");
            check(!tracker.onTerminalContentUpdated(prompt + "g", {}, true)
                  && tracker.onTerminalContentUpdated(prompt + "gi", {}, true),
                  "After empty backspace the next burst still requires exactly its own echo");
            tracker.onLocalKey(prompt + "gi", {}, true, false, "t status");
            check(tracker.commandForHistory(prompt + "gi").isEmpty()
                  && tracker.onTerminalContentUpdated(prompt + "git status", {}, true)
                  && tracker.commandForHistory(prompt + "git status") == "git status",
                  "A Tab suffix must echo before Enter can capture the completed command");
        }

        // P1-2: Line-by-line locked broadcast excludes unready targets at start, evicts dropped targets,
        // and detects rapid disconnect+reconnect via connectionGeneration so a new session never gets tail lines.
        struct MockBroadcastTarget {
            bool ready = true;
            quint64 gen = 1;
            QList<QPair<quint64, QString>> received;
        };
        auto isReady = [](MockBroadcastTarget *t) { return t->ready; };
        auto getGen = [](MockBroadcastTarget *t) { return t->gen; };
        {
            WoCommandDispatch::SerialEndpointState endpoint;
            MockBroadcastTarget serial;
            auto refresh = [&](const QString &key) {
                if(endpoint.update(true, key)) {
                    ++serial.gen;
                }
            };
            refresh("COM:COM7:123");
            auto locked = WoCommandDispatch::filterReadyTargetsForLock(
                QList<MockBroadcastTarget*>{&serial}, isReady, getGen);
            auto sendLine = [&](const QString &line) {
                WoCommandDispatch::dispatchLockedSequenceChunk(locked, isReady, getGen,
                    [&](MockBroadcastTarget *t) { t->received.append(qMakePair(t->gen, line)); return true; },
                    nullptr, nullptr);
            };
            sendLine("first");
            refresh("COM:COM7:123");
            refresh("COM:COM7:123");
            sendLine("second");
            check(serial.received.size() == 2 && locked.size() == 1,
                  "Polling an unchanged serial endpoint keeps a sequence locked");
            refresh("COM:COM7:456");
            sendLine("third");
            check(serial.received.size() == 2 && locked.isEmpty(),
                  "Reopening the same port on a new device drops the remaining lines");
            check(endpoint.update(true, "UDPServer:peer:1") && !endpoint.update(true, "UDPServer:peer:1")
                  && endpoint.update(true, "UDPServer:peer:2") && endpoint.update(false, "UDPServer:none"),
                  "Unchanged peer list selection is stable but socket replacement and disconnect are observed");
        }
        {
            // Case 1: Target B is connecting at start, becomes ready before line 2 -> B must NOT receive [line2, line3]
            MockBroadcastTarget a, b;
            a.ready = true;
            b.ready = false;
            QList<MockBroadcastTarget*> all;
            all << &a << &b;
            auto locked = WoCommandDispatch::filterReadyTargetsForLock(all, isReady, getGen);
            check(locked.size() == 1 && locked.at(0).target == &a && locked.at(0).generation == 1,
                  "P1-2: filterReadyTargetsForLock excludes unready terminals and records generation");

            const QStringList seq = QStringList() << "cd /tmp/build" << "rm -rf *" << "pwd";
            for(int step = 0; step < seq.size(); ++step) {
                if(step == 1) {
                    b.ready = true;
                }
                int sent = 0, skipped = 0;
                WoCommandDispatch::dispatchLockedSequenceChunk(
                    locked, isReady, getGen,
                    [&](MockBroadcastTarget *t) { t->received.append(qMakePair(t->gen, seq.at(step))); return true; },
                    &sent, &skipped);
                check(sent == 1 && skipped == 0, "P1-2 case 1: step dispatches only to initially ready target");
            }
            check(a.received.size() == 3 && b.received.isEmpty(),
                  "P1-2 case 1: late-connecting target never receives partial tail of command sequence");
        }
        {
            // Case 2: Both A and B ready for line 1; B disconnects for line 2 and reconnects before line 3 ->
            // B must be evicted on line 2 and NEVER receive line 3 after missing line 2.
            MockBroadcastTarget a, b;
            QList<MockBroadcastTarget*> all;
            all << &a << &b;
            auto locked = WoCommandDispatch::filterReadyTargetsForLock(all, isReady, getGen);

            const QStringList seq = QStringList() << "cd /tmp/build" << "mkdir sub && cd sub" << "rm -rf *";
            int sent = 0, skipped = 0;
            WoCommandDispatch::dispatchLockedSequenceChunk(
                locked, isReady, getGen,
                [&](MockBroadcastTarget *t) { t->received.append(qMakePair(t->gen, seq.at(0))); return true; },
                &sent, &skipped);
            check(sent == 2 && skipped == 0, "P1-2 case 2: line 1 delivered to both targets");

            b.ready = false;
            b.gen++;
            WoCommandDispatch::dispatchLockedSequenceChunk(
                locked, isReady, getGen,
                [&](MockBroadcastTarget *t) { t->received.append(qMakePair(t->gen, seq.at(1))); return true; },
                &sent, &skipped);
            check(sent == 1 && skipped == 1 && locked.size() == 1,
                  "P1-2 case 2: disconnected target is skipped and evicted on line 2");

            b.ready = true;
            b.gen++;
            WoCommandDispatch::dispatchLockedSequenceChunk(
                locked, isReady, getGen,
                [&](MockBroadcastTarget *t) { t->received.append(qMakePair(t->gen, seq.at(2))); return true; },
                &sent, &skipped);
            check(sent == 1 && skipped == 0 && a.received.size() == 3 && b.received.size() == 1,
                  "P1-2 case 2: reconnected target never receives line 3 after missing line 2");
        }
        {
            // Case 3: Rapid disconnect + reconnect between line 1 and line 2 (target C is already
            // ECS_Connected again by the time line 2 fires, but its connectionGeneration bumped!)
            MockBroadcastTarget a, b, c;
            a.ready = true;  a.gen = 1;
            b.ready = false; b.gen = 1;
            c.ready = true;  c.gen = 1;
            QList<MockBroadcastTarget*> all;
            all << &a << &b << &c;
            auto locked = WoCommandDispatch::filterReadyTargetsForLock(all, isReady, getGen);
            check(locked.size() == 2, "P1-2 case 3: A and C locked, B excluded");

            int sent = 0, skipped = 0;
            WoCommandDispatch::dispatchLockedSequenceChunk(
                locked, isReady, getGen,
                [&](MockBroadcastTarget *t) { t->received.append(qMakePair(t->gen, QStringLiteral("cd /tmp"))); return true; },
                &sent, &skipped);
            check(sent == 2 && skipped == 0, "P1-2 case 3: line 1 sent to A and C");

            // C disconnects and finishes reconnecting BEFORE line 2 is sent (still ready=true, gen=2!)
            c.ready = true;
            c.gen = 2;
            WoCommandDispatch::dispatchLockedSequenceChunk(
                locked, isReady, getGen,
                [&](MockBroadcastTarget *t) { t->received.append(qMakePair(t->gen, QStringLiteral("pwd"))); return true; },
                &sent, &skipped);
            check(sent == 1 && skipped == 1 && locked.size() == 1,
                  "P1-2 case 3: rapidly reconnected C is detected via connectionGeneration and evicted");
            check(a.received.size() == 2
                  && b.received.isEmpty()
                  && c.received.size() == 1 && c.received.at(0).first == 1 && c.received.at(0).second == "cd /tmp",
                  "P1-2 case 3: C's new connection (gen=2) never receives tail command 'pwd'");
        }
    }

    // 9. Regression: Font change must not cause cumulative cursor misalignment (synthetic-bold & proportional fonts)
    {
        QKxTermItem fontTerm;
        fontTerm.resize(900, 300);
        fontTerm.updateTermSize();
        fontTerm.setOutputHighlightEnabled(false);
        QCoreApplication::processEvents(); // drain any queued startup diagnostic messages

        auto verifyRenderedAlignment = [&](const QString &family, int pt, bool bold, const char *label) {
            fontTerm.parse("\x1b" "c"); // RIS reset to (0,0) and clean attributes
            fontTerm.setTerminalFont(family, pt);
            const int cw = fontTerm.cellWidth();
            const int ch = fontTerm.cellHeight();
            check(cw > 0 && ch > 0, label);

            QByteArray payload;
            if(bold) {
                payload.append("\x1b[1m");
            }
            payload.append(QByteArray(40, 'M'));
            fontTerm.parse(payload);
            {
                // Allow QKxTermItem's 20ms repaint coalescing timer (m_ticker) to flush m_image.
                QEventLoop loop;
                QTimer::singleShot(45, &loop, SLOT(quit()));
                loop.exec();
            }

            const QRect curPx = fontTerm.cursorViewportRect();
            if(curPx.left() != 40 * cw) {
                const QSize ts = fontTerm.termSize();
                const QStringList lines = fontTerm.recentPrimaryLines(6);
                std::fprintf(stderr, "  diag [%s]: fam=%s pt=%d widget=%dx%d term=%dx%d cw=%d ch=%d curPx=(%d,%d,%dx%d) expectedLeft=%d lines=%d\n",
                             label,
                             fontTerm.terminalFont().family().toUtf8().constData(),
                             fontTerm.terminalFont().pointSize(),
                             fontTerm.width(), fontTerm.height(),
                             ts.width(), ts.height(),
                             cw, ch, curPx.left(), curPx.top(), curPx.width(), curPx.height(), 40 * cw,
                             lines.size());
                for(int li = 0; li < lines.size(); ++li) {
                    std::fprintf(stderr, "    line[%d]=<%s>\n", li, lines.at(li).toUtf8().constData());
                }
            }
            check(curPx.left() == 40 * cw, label);

            // Render onto QImage and verify the last character ('M' at col 39) actually draws
            // inside [39*cw, 40*cw) right next to the cursor at 40*cw (no cumulative drift!).
            QImage img(fontTerm.size(), QImage::Format_ARGB32_Premultiplied);
            img.fill(Qt::black);
            fontTerm.render(&img);

            // Determine background color from an empty pixel far to the right on row 0
            const int sampleX = qMin(img.width() - 2, 55 * cw);
            const int sampleY = qMin(img.height() - 2, ch / 2);
            const QRgb bgRgb = img.pixel(sampleX, sampleY);

            int rightmostGlyphX = -1;
            const int scanLimitX = qMin(img.width(), 40 * cw);
            const int scanLimitY = qMin(img.height(), ch);
            for(int x = scanLimitX - 1; x >= 0; --x) {
                bool found = false;
                for(int y = 0; y < scanLimitY; ++y) {
                    if(img.pixel(x, y) != bgRgb) {
                        found = true;
                        break;
                    }
                }
                if(found) {
                    rightmostGlyphX = x;
                    break;
                }
            }
            // Under offscreen without system fonts, glyphs may not paint pixels; only check pixel drift when painted.
            if(rightmostGlyphX >= 0) {
                const int col39Start = 39 * cw;
                if(!(rightmostGlyphX >= col39Start - 1 && rightmostGlyphX < 40 * cw)) {
                    std::fprintf(stderr, "  diag [%s]: cw=%d rightmostGlyphX=%d expected=[%d,%d)\n",
                                 label, cw, rightmostGlyphX, col39Start - 1, 40 * cw);
                }
                check(rightmostGlyphX >= col39Start - 1 && rightmostGlyphX < 40 * cw, label);
            }
        };

        const QStringList fams = QFontDatabase().families();
        verifyRenderedAlignment(fontTerm.terminalFont().family(), 12, false, "Font alignment: default font regular");

        if(fams.contains(QStringLiteral("Lucida Console"))) {
            fontTerm.setTerminalFont(QStringLiteral("Lucida Console"), 12);
            QFontMetricsF fmReg(fontTerm.terminalFont(), &fontTerm);
            const int expectedRegW = qRound(fmReg.horizontalAdvance(QLatin1Char('M')));
            check(fontTerm.cellWidth() == expectedRegW,
                  "Font metrics: Lucida Console cellWidth uses regular advance (not inflated synthetic bold)");
            check(fontTerm.isAsciiStyleUniform(0),
                  "Font metrics: Lucida Console regular style is uniform fast-path");
            QFont ftBold = fontTerm.terminalFont();
            ftBold.setBold(true);
            QFontMetricsF fmBold(ftBold, &fontTerm);
            if(qAbs(fmBold.horizontalAdvance(QLatin1Char('M')) - qreal(expectedRegW)) > 0.05) {
                check(!fontTerm.isAsciiStyleUniform(1),
                      "Font metrics: Lucida Console synthetic-bold style uses grid-locked per-cell rendering");
            }
            verifyRenderedAlignment(QStringLiteral("Lucida Console"), 12, false, "Font alignment: Lucida Console regular");
            verifyRenderedAlignment(QStringLiteral("Lucida Console"), 12, true,  "Font alignment: Lucida Console bold");
        }
        if(fams.contains(QStringLiteral("Arial"))) {
            fontTerm.setTerminalFont(QStringLiteral("Arial"), 12);
            check(!fontTerm.isAsciiStyleUniform(0),
                  "Font metrics: proportional Arial automatically uses grid-locked per-cell rendering");
            verifyRenderedAlignment(QStringLiteral("Arial"), 12, false, "Font alignment: Arial proportional regular");
        }
        if(fams.contains(QStringLiteral("Consolas"))) {
            fontTerm.setTerminalFont(QStringLiteral("Consolas"), 12);
            check(fontTerm.isAsciiStyleUniform(0) && fontTerm.isAsciiStyleUniform(1),
                  "Font metrics: Consolas keeps fast-path for regular and bold");
            verifyRenderedAlignment(QStringLiteral("Consolas"), 12, false, "Font alignment: Consolas regular");
        }
    }

    // Saved usernames, passwords, and account combos (QWoCredentialVault helpers)
    {
        QStringList users = WoCredentialVaultUtil::normalizeUsernames(
            QStringList() << "admin" << " " << "admin" << "ubuntu");
        check(users.size() == 3 && users.at(0) == "admin" && users.at(1) == "ubuntu" && users.contains("root"),
              "normalizeUsernames deduplicates and always keeps root available");

        QList<WoSavedPassword> pwds;
        WoSavedPassword p1;
        p1.id = QStringLiteral("p1");
        p1.label = QStringLiteral("Intranet");
        p1.password = QStringLiteral("Pass123!");
        p1.isDefault = true;
        pwds << p1;
        QList<WoSavedPassword> pwdsRt = WoCredentialVaultUtil::deserializePasswords(
            WoCredentialVaultUtil::serializePasswords(pwds));
        check(pwdsRt.size() == 1 && pwdsRt.at(0).label == "Intranet"
                  && pwdsRt.at(0).password == "Pass123!" && pwdsRt.at(0).isDefault,
              "saved passwords serialize and deserialize cleanly");

        QList<WoSavedAccountCombo> combos;
        WoSavedAccountCombo c1;
        c1.id = QStringLiteral("c1");
        c1.label = QStringLiteral("Prod");
        c1.username = QStringLiteral("root");
        c1.password = QStringLiteral("RootPwd!");
        c1.isDefault = true;
        combos << c1;
        QList<WoSavedAccountCombo> combosRt = WoCredentialVaultUtil::deserializeCombos(
            WoCredentialVaultUtil::serializeCombos(combos));
        check(combosRt.size() == 1 && combosRt.at(0).username == "root"
                  && combosRt.at(0).password == "RootPwd!" && combosRt.at(0).isDefault,
              "saved account combos serialize and deserialize cleanly");

        QString defU, defP;
        WoCredentialVaultUtil::resolveNewSessionDefaults("ubuntu", pwdsRt, combosRt, &defU, &defP);
        check(defU == "root" && defP == "RootPwd!",
              "default account combo takes precedence over standalone username/password defaults");

        combosRt[0].isDefault = false;
        WoCredentialVaultUtil::resolveNewSessionDefaults("ubuntu", pwdsRt, combosRt, &defU, &defP);
        check(defU == "ubuntu" && defP == "Pass123!",
              "standalone default username and password apply when no default combo is set");
    }

    // Built-in WebView2 browser URL normalization helpers
    {
        check(WoWebBrowserUtil::restorableUrl("https://a:b@example.com:8443/a%20b?token=123#secret")
                  == "https://example.com:8443/a%20b",
              "Restored Web tabs omit credentials, query strings and fragments");
        check(WoWebBrowserUtil::restorableUrl("data:text/plain,private").isEmpty()
              && WoWebBrowserUtil::restorableUrl("about:blank").isEmpty()
              && WoWebBrowserUtil::restorableUrl("http:").isEmpty()
              && WoWebBrowserUtil::restorableUrl("https://").isEmpty()
              && WoWebBrowserUtil::restorableUrl("https:///path").isEmpty(),
              "Transient and hostless HTTP(S) pages are not saved for startup");
        check(WoWebBrowserUtil::restorableUrl("file:///C:/docs/index.html?x=1#top")
                  == "file:///C:/docs/index.html",
              "Local file URLs remain restorable with query and fragment stripped");
        check(WoWebBrowserUtil::normalizeUrl("10.190.127.33") == "http://10.190.127.33",
              "normalizeUrl defaults plain IPv4 intranet host to http://");
        check(WoWebBrowserUtil::normalizeUrl("10.190.127.33:8006") == "https://10.190.127.33:8006",
              "normalizeUrl defaults Proxmox/HTTPS admin port 8006 to https://");
        check(WoWebBrowserUtil::normalizeUrl("https://192.168.1.1/login") == "https://192.168.1.1/login",
              "normalizeUrl preserves explicit https:// scheme");
        check(WoWebBrowserUtil::normalizeUrl("example.com") == "https://example.com",
              "normalizeUrl defaults public domain to https://");
        check(WoWebBrowserUtil::normalizeUrl("") == "about:blank",
              "normalizeUrl maps empty input to about:blank");
    }

    // Clear screen / clear all resets both QKxScreen and libvterm cursor to top row (0, 0)
    {
        QKxTermItem clearTerm;
        clearTerm.resize(800, 400);
        clearTerm.parse("\033[2J\033[Hline1\r\nline2\r\nline3\r\nline4\r\nline5\r\nroot@box:~# ");
        clearTerm.cleanAll();
        clearTerm.parse("after_clear");
        QString before, after;
        check(clearTerm.currentCursorLineParts(&before, &after)
                  && before == "after_clear" && after.isEmpty(),
              "cleanAll resets libvterm cursor to top-left so subsequent output starts fresh at row 0");
    }

    // Terminal type ($TERM) helper: presets, sanitization, external mapping, resolution hierarchy
    {
        const QStringList presets = WoTerminalType::standardTypes();
        check(presets.contains("xterm-256color") && presets.contains("xterm")
                  && presets.contains("vt100") && presets.contains("vt220")
                  && presets.contains("ansi") && presets.contains("dumb"),
              "WoTerminalType::standardTypes includes standard emulation presets");

        check(WoTerminalType::sanitize("  vt100  ") == "vt100",
              "WoTerminalType::sanitize trims valid TERM names");
        check(WoTerminalType::sanitize("xterm+256color") == "xterm+256color",
              "WoTerminalType::sanitize allows alnum, dot, dash, underscore, plus");
        check(WoTerminalType::sanitize("") == "xterm-256color",
              "WoTerminalType::sanitize falls back on empty input");
        check(WoTerminalType::sanitize("xterm;rm -rf /") == "xterm-256color"
                  && WoTerminalType::sanitize("vt100/bad") == "xterm-256color"
                  && WoTerminalType::sanitize("dumb\r\n") == "xterm-256color"
                  && WoTerminalType::sanitize(QString(65, QLatin1Char('a'))) == "xterm-256color",
              "WoTerminalType::sanitize rejects shell metacharacters, slashes, newlines, and >64 chars");

        check(WoTerminalType::mapExternalEmulation("Xterm") == "xterm"
                  && WoTerminalType::mapExternalEmulation("VT100") == "vt100"
                  && WoTerminalType::mapExternalEmulation("VT220") == "vt220"
                  && WoTerminalType::mapExternalEmulation("ANSI") == "ansi"
                  && WoTerminalType::mapExternalEmulation("Linux") == "linux"
                  && WoTerminalType::mapExternalEmulation("Dumb") == "dumb"
                  && WoTerminalType::mapExternalEmulation("Xterm-256") == "xterm-256color"
                  && WoTerminalType::mapExternalEmulation("Default").isEmpty()
                  && WoTerminalType::mapExternalEmulation("bad/term").isEmpty(),
              "WoTerminalType::mapExternalEmulation normalizes CRT/WindTerm emulation names");

        QVariantMap sessCfg, globCfg;
        check(WoTerminalType::resolve(sessCfg, globCfg, "xterm") == "xterm",
              "WoTerminalType::resolve uses protocol fallback when neither session nor global sets termType");
        globCfg.insert("termType", "vt100");
        check(WoTerminalType::resolve(sessCfg, globCfg, "xterm") == "vt100",
              "WoTerminalType::resolve uses global default when session omits termType");
        sessCfg.insert("termType", "dumb");
        check(WoTerminalType::resolve(sessCfg, globCfg, "xterm") == "dumb",
              "WoTerminalType::resolve prefers per-session termType over global default");
        sessCfg.insert("termType", "invalid/value");
        check(WoTerminalType::resolve(sessCfg, globCfg, "xterm") == "vt100",
              "WoTerminalType::resolve ignores invalid per-session value and falls back to global");
        check(WoTerminalType::isDumb("DUMB") && !WoTerminalType::isDumb("xterm"),
              "WoTerminalType::isDumb matches case-insensitively");
    }

    // Simulate changing the paint device DPI without relying on a second monitor.
    {
        class DpiTerm : public QKxTermItem {
        public:
            int dpi = 96;
            int metric(PaintDeviceMetric key) const override {
                if(key == PdmDpiX || key == PdmDpiY) {
                    return dpi;
                }
                return QKxTermItem::metric(key);
            }
        } term;
        term.setTerminalFont(QFontDatabase::systemFont(QFontDatabase::FixedFont).family(), 12);
        term.show();
        QCoreApplication::processEvents();
        term.setTermName(QStringLiteral("prod-host-01"));
        term.showTermName(true);
        const QSize initialCell(term.cellWidth(), term.cellHeight());
        term.resize(initialCell.width() * 34, initialCell.height() * 18);
        QCoreApplication::processEvents();
        const QSize initialGrid(34, 18);
        check(term.termSize() == initialGrid, "96 DPI baseline grid matches the cell metrics");

        int notifications = 0;
        QSize reported;
        QObject::connect(&term, &QKxTermItem::termSizeChanged, [&](int rows, int cols) {
            ++notifications;
            reported = QSize(cols, rows);
        });
        auto changeScreen = [&](int dpi) {
            term.dpi = dpi;
            for(int i = 0; i < 3; ++i) {
                QEvent screenEv(QEvent::ScreenChangeInternal);
                QCoreApplication::sendEvent(&term, &screenEv);
            }
            QCoreApplication::sendPostedEvents(&term, QEvent::MetaCall);
        };
        changeScreen(144);
        const QSize largeCell(term.cellWidth(), term.cellHeight());
        const QSize smallGrid(term.width() / qMax(1, largeCell.width()),
                              term.height() / qMax(1, largeCell.height()));
        check(largeCell.width() > initialCell.width() && largeCell.height() > initialCell.height()
                  && smallGrid.width() < 30 && smallGrid.height() < initialGrid.height(),
              "96 to 144 DPI increases cell metrics and reduces the terminal grid");
        check(notifications == 1 && reported == smallGrid && term.termSize() == smallGrid,
              "A screen-change burst sends one backend resize with the new columns and rows");
        changeScreen(144);
        term.refreshDisplayMetrics(true);
        check(notifications == 1, "Unchanged grid suppresses redundant DPI resize requests");

        changeScreen(96);
        check(term.termSize() == initialGrid && notifications == 2,
              "Returning to 96 DPI restores the original grid exactly once");
        term.hide();
        notifications = 0;
        changeScreen(144);
        check(term.cellWidth() == largeCell.width() && term.cellHeight() == largeCell.height()
                  && term.termSize() == initialGrid && notifications == 0,
              "Hidden narrow panes defer the grid resize after recomputing font metrics");
        term.show();
        QCoreApplication::processEvents();
        check(term.termSize() == smallGrid && notifications == 1 && reported == smallGrid,
              "Showing a deferred pane at unchanged geometry updates its grid and backend once");
        term.updateTermSize();
        check(notifications == 2 && reported == smallGrid,
              "Explicit PTY synchronization still sends the current size");
    }

    // Regression: Audit fixes for hex parser, column-0 Starship prompt, and regex search safety
    {
        QByteArray hexOut;
        QString hexErr;
        check(!WoCommandDispatch::parseHexString("0x1 0x2", &hexOut, &hexErr),
              "parseHexString rejects odd-width 0x tokens instead of merging into 0x12");
        check(!WoCommandDispatch::parseHexString("10x3", &hexOut, &hexErr),
              "parseHexString rejects embedded 0x inside a token");

        const QString col0Cmd = WoCommandHistoryUtil::extractTypedCommand(
            QString::fromUtf8("\xe2\x9d\xaf git status"));
        check(col0Cmd == QStringLiteral("git status"),
              "extractTypedCommand handles column-0 Starship prompt delimiter");

        QKxTermItem searchTerm;
        searchTerm.resize(600, 240);
        searchTerm.parse("alpha beta gamma\r\nfoo bar baz\r\n");
        QCoreApplication::processEvents();
        // Zero-length regex and capture-group regex must not crash or infinite-loop
        searchTerm.find(QStringLiteral("^"), false, true);
        searchTerm.findAll(false, true);
        searchTerm.find(QStringLiteral("a*"), false, true);
        searchTerm.findAll(false, true);
        check(searchTerm.find(QStringLiteral("(foo) (bar)"), false, true),
              "Regex search with capture groups succeeds safely");
        searchTerm.findAll(false, true);
    }

    std::printf("test_audit_fixes: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
