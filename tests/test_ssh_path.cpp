#include <QApplication>
#include <cstdio>

#include "qkxtermitem.h"
#include "qwosshpathresolver.h"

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

    // 1. Prompt line parsing across common Linux/Unix shells
    check(SshPathResolver::parsePromptLinePath("ubuntu@VM-0-13-ubuntu:~$ ") == "~",
          "Ubuntu home prompt");
    check(SshPathResolver::parsePromptLinePath("ubuntu@VM-0-13-ubuntu:~/work/app$ ls -la") == "~/work/app",
          "Ubuntu subdir prompt with typed command");
    check(SshPathResolver::parsePromptLinePath("root@prod-01:/var/log/nginx# tail -f access.log") == "/var/log/nginx",
          "Root absolute prompt");
    check(SshPathResolver::parsePromptLinePath("[root@centos7 /etc/nginx/conf.d]# ") == "/etc/nginx/conf.d",
          "CentOS bracketed absolute prompt");
    check(SshPathResolver::parsePromptLinePath("[ubuntu@vm ~/projects]$ git status") == "~/projects",
          "Bracketed home-relative prompt");
    check(SshPathResolver::parsePromptLinePath("(venv) dev@host:/opt/my project$ ") == "/opt/my project",
          "Virtualenv prompt with space in path");
    check(SshPathResolver::parsePromptLinePath("/var/www/html # ") == "/var/www/html",
          "Minimal path-first prompt");
    check(SshPathResolver::parsePromptLinePath("[root@centos7 nginx]# ").isEmpty(),
          "Relative basename-only CentOS prompt safely returns empty");
    check(SshPathResolver::parsePromptLinePath("some random output line").isEmpty(),
          "Non-prompt line returns empty");
    check(SshPathResolver::parsePromptLinePath("user@host:~/.../foo$ ").isEmpty(),
          "Truncated ellipsis prompt path is rejected");
    check(SshPathResolver::parsePromptLinePath(
              QString::fromUtf8("\xEE\x82\xB6\xEF\x85\xBC skdong \xEE\x82\xB0 ~ \xEE\x82\xB0 \xEF\x80\x97 11:04 \xEE\x82\xB4 > ")) == "~",
          "Starship Powerline pill prompt at home");
    check(SshPathResolver::parsePromptLinePath(
              QString::fromUtf8("\xEE\x82\xB6\xEF\x85\xBC skdong \xEE\x82\xB0 /var/log/my app \xEE\x82\xB0 \xEF\x80\x97 11:04 \xEE\x82\xB4 \xE2\x9D\xAF ls -la")) == "/var/log/my app",
          "Starship Powerline pill prompt with spaces in path and typed command");
    check(SshPathResolver::parsePromptLinePath("skdong ~/work/repo 11:04 > ") == "~/work/repo",
          "Plain ASCII Starship prompt with timestamp");
    check(SshPathResolver::parsePromptLinePath("echo /etc/passwd > /dev/null").isEmpty(),
          "Shell redirection line is not mistaken for prompt");

    // 1b. Rocky/RHEL short \W basename prompt + screen `cd` history cross-verification
    check(SshPathResolver::parsePromptShortBasename("[root@host-10-190-127-33 home]# ") == "home",
          "Rocky/RHEL bracketed short basename extracted");
    check(SshPathResolver::resolvePathFromScreenLines(
              QString(),
              QStringList() << "[root@host-10-190-127-33 ~]# cd /home"
                            << "[root@host-10-190-127-33 home]# ") == "/home",
          "Rocky Bash \\W prompt resolves absolute cd /home");
    check(SshPathResolver::resolvePathFromScreenLines(
              QStringLiteral("/home"),
              QStringList() << "[root@host-10-190-127-33 home]# cd skdong/work"
                            << "[root@host-10-190-127-33 work]# ") == "/home/skdong/work",
          "Rocky Bash \\W prompt resolves relative cd from cached path");
    check(SshPathResolver::resolvePathFromScreenLines(
              QStringLiteral("/home"),
              QStringList() << "[root@host-10-190-127-33 home]# cd /nonexistent"
                            << "-bash: cd: /nonexistent: No such file or directory"
                            << "[root@host-10-190-127-33 home]# ") == "/home",
          "Failed cd rejected via basename mismatch; keeps cached /home");
    check(SshPathResolver::resolvePathFromScreenLines(
              QStringLiteral("/home/skdong"),
              QStringList() << "[root@host-10-190-127-33 home]# cd skdong"
                            << "[root@host-10-190-127-33 skdong]# ls"
                            << "[root@host-10-190-127-33 skdong]# ") == "/home/skdong",
          "Already-applied historical relative cd is not re-applied");
    check(SshPathResolver::applyCdTarget(QStringLiteral("/home"), QString(), QStringLiteral("~bob")).isEmpty(),
          "cd ~user is not resolved as a relative path");
    check(SshPathResolver::applyCdTarget(QStringLiteral("/home"), QString(), QStringLiteral("~/src")) == "~/src",
          "cd ~/dir still resolves under home");

    // 1c. P2-3: Failed same-basename cd, pre-prompt cd, and trusted OSC path priority
    check(SshPathResolver::resolvePathFromScreenLines(
              QStringLiteral("/srv/app"),
              QStringList() << "[root@r app]# cd /backup/app"
                            << "bash: cd: /backup/app: Permission denied"
                            << "[root@r app]# ") == "/srv/app",
          "P2-3: Failed cd to same-basename dir (/srv/app -> /backup/app) keeps /srv/app");
    check(SshPathResolver::resolvePathFromScreenLines(
              QStringLiteral("/srv/app"),
              QStringList() << "[root@r app]# cd /backup/app"
                            << QString::fromUtf8("bash: cd: /backup/app: \xE6\x9D\x83\xE9\x99\x90\xE4\xB8\x8D\xE5\xA4\x9F")
                            << "[root@r app]# ") == "/srv/app",
          "P2-3: Localized failed cd to same-basename dir keeps /srv/app");
    check(SshPathResolver::resolvePathFromScreenLines(
              QStringLiteral("/srv/app"),
              QStringList() << "[root@r app]# cd /backup/app"
                            << "unexpected diagnostic output"
                            << "[root@r app]# ") == "/srv/app",
          "P2-3: Same-basename cd with unexpected output stays conservative and keeps /srv/app");
    check(SshPathResolver::resolvePathFromScreenLines(
              QStringLiteral("/srv/app"),
              QStringList() << "[root@r app]# cd /backup/app"
                            << "") == "/srv/app",
          "P2-3: Pending cd is never adopted before a new prompt arrives");
    check(SshPathResolver::resolvePathFromScreenLines(
              QStringLiteral("/srv/app"),
              QStringList() << "[root@r app]# cd /backup/app"
                            << "[root@r app]# ",
              true) == "/srv/app",
          "P2-3: Trusted OSC path takes priority over speculative same-basename cd");
    check(SshPathResolver::resolvePathFromScreenLines(
              QStringLiteral("/home"),
              QStringList() << "[root@r home]# cd /srv/app"
                            << "[root@r app]# cd /backup/app"
                            << "bash: cd: /backup/app: Permission denied"
                            << "[root@r app]# ") == "/srv/app",
          "P2-3: Multi-step Rocky cd followed by failed same-basename cd keeps /srv/app");

    // 2. Live prompt vs cached OSC fallback selection
    check(SshPathResolver::selectBestRemotePath("~/old", "root@srv:/etc/systemd# ") == "/etc/systemd",
          "Live prompt overrides stale cached title path (e.g. after sudo -i)");
    check(SshPathResolver::selectBestRemotePath("/var/log/app", "[root@centos app]# ") == "/var/log/app",
          "Cached OSC path used when prompt only shows basename");

    // 3. End-to-end OSC 7 (standard CWD escape) + cursor line reading in QKxTermItem/libvterm
    {
        QKxTermItem term;
        term.resize(800, 400);
        QString lastPath;
        QObject::connect(&term, &QKxTermItem::activePathArrived, [&](const QString &p) {
            lastPath = p;
        });

        // OSC 7 with percent-encoded space and UTF-8 Chinese
        term.parse("\033]7;file://myhost/var/log/my%20app/%E6%B5%8B%E8%AF%95\007");
        check(lastPath == QString::fromUtf8("/var/log/my app/测试"),
              "OSC 7 emits decoded UTF-8 + space working directory");

        // OSC 7 with ST terminator
        term.parse("\033]7;file:///etc/nginx/\033\\");
        check(lastPath == "/etc/nginx",
              "OSC 7 with ST terminator strips trailing slash");

        // OSC 0 title with escaped tilde from RHEL/Rocky Bash 5.x and bare path title
        term.parse("\033]0;root@rocky9:\\~/work\007");
        check(lastPath == "~/work",
              "OSC 0 title normalizes escaped backslash-tilde");
        term.parse("\033]0;/var/log/nginx\007");
        check(lastPath == "/var/log/nginx",
              "OSC 0 bare absolute path title is accepted");

        // Cursor line + recentPrimaryLines reading on primary screen
        term.parse("\033[2J\033[H[root@rocky9 ~]# cd /opt/deploy\r\n[root@rocky9 deploy]# ");
        QStringList recent = term.recentPrimaryLines(6);
        check(SshPathResolver::resolvePathFromScreenLines(QString(), recent) == "/opt/deploy",
              "recentPrimaryLines + resolvePathFromScreenLines resolves Rocky short prompt");

        // P2-1: Repeated probing on nested same-basename directory (/srv/app -> cd app -> /srv/app/app)
        // must be idempotent and never keep appending /app/app/app on identical screen content.
        {
            term.parse("\033[2J\033[H[root@r app]# cd app\r\n[root@r app]# pwd\r\n/srv/app/app\r\n[root@r app]# ");
            qint64 lastLineId = -1;
            QVector<qint64> ids1;
            QStringList lines1 = term.recentPrimaryLinesWithIds(12, &ids1);
            QString p1 = SshPathResolver::resolvePathFromScreenLinesWithAnchors(
                QStringLiteral("/srv/app"), lines1, ids1, &lastLineId, false);
            check(p1 == "/srv/app/app",
                  "P2-1: first probe after nested cd app resolves /srv/app/app");

            // Second probe on the exact same screen must stay /srv/app/app (not /srv/app/app/app)
            QVector<qint64> ids2;
            QStringList lines2 = term.recentPrimaryLinesWithIds(12, &ids2);
            QString p2 = SshPathResolver::resolvePathFromScreenLinesWithAnchors(
                p1, lines2, ids2, &lastLineId, false);
            check(p2 == "/srv/app/app",
                  "P2-1: repeated probe on same screen stays /srv/app/app");

            // Another non-cd command (ls) still must not replay the old cd app
            term.parse("ls\r\nfile1\r\n[root@r app]# ");
            QVector<qint64> ids3;
            QStringList lines3 = term.recentPrimaryLinesWithIds(12, &ids3);
            QString p3 = SshPathResolver::resolvePathFromScreenLinesWithAnchors(
                p2, lines3, ids3, &lastLineId, false);
            check(p3 == "/srv/app/app",
                  "P2-1: subsequent non-cd output does not replay old cd app");

            // A genuinely new `cd app` on a new logical line DOES advance to /srv/app/app/app
            term.parse("cd app\r\n[root@r app]# ");
            QVector<qint64> ids4;
            QStringList lines4 = term.recentPrimaryLinesWithIds(12, &ids4);
            QString p4 = SshPathResolver::resolvePathFromScreenLinesWithAnchors(
                p3, lines4, ids4, &lastLineId, false);
            check(p4 == "/srv/app/app/app",
                  "P2-1: genuine second cd app on a new line resolves /srv/app/app/app");

            // Probing again stays at /srv/app/app/app
            QVector<qint64> ids5;
            QStringList lines5 = term.recentPrimaryLinesWithIds(12, &ids5);
            QString p5 = SshPathResolver::resolvePathFromScreenLinesWithAnchors(
                p4, lines5, ids5, &lastLineId, false);
            check(p5 == "/srv/app/app/app",
                  "P2-1: repeated probe after second cd app stays /srv/app/app/app");
        }

        // P2-1b: Terminal width reflow (900 -> 380 -> 260 -> 900) must preserve logical line IDs
        // and never replay an already-consumed `cd app` command.
        {
            QKxTermItem reflowTerm;
            reflowTerm.resize(900, 400);
            reflowTerm.parse("\033[2J\033[H"
                             "[root@r app]# echo this_is_a_long_line_that_will_wrap_when_terminal_width_shrinks_down_to_380px\r\n"
                             "this_is_a_long_line_that_will_wrap_when_terminal_width_shrinks_down_to_380px\r\n"
                             "[root@r app]# cd app\r\n"
                             "[root@r app]# pwd\r\n"
                             "/srv/app/app\r\n"
                             "[root@r app]# ");
            SshPathResolver::PathTrackerState tracker;
            tracker.currentPath = QStringLiteral("/srv/app");

            QVector<qint64> ids;
            QStringList lines = reflowTerm.recentPrimaryLinesWithIds(12, &ids);
            check(SshPathResolver::resolvePathWithTracker(tracker, lines, ids) == "/srv/app/app",
                  "P2-1 reflow: initial probe resolves /srv/app/app");
            lines = reflowTerm.recentPrimaryLinesWithIds(12, &ids);
            check(SshPathResolver::resolvePathWithTracker(tracker, lines, ids) == "/srv/app/app",
                  "P2-1 reflow: repeated probe at 900px stays /srv/app/app");

            // Shrink width from 900 to 380 (triggers history + viewport reflow)
            reflowTerm.resize(380, 400);
            QCoreApplication::processEvents();
            lines = reflowTerm.recentPrimaryLinesWithIds(12, &ids);
            check(SshPathResolver::resolvePathWithTracker(tracker, lines, ids) == "/srv/app/app",
                  "P2-1 reflow: shrinking width 900->380 does not replay cd app");

            // Shrink further to 260 and expand back to 900
            reflowTerm.resize(260, 400);
            QCoreApplication::processEvents();
            lines = reflowTerm.recentPrimaryLinesWithIds(12, &ids);
            check(SshPathResolver::resolvePathWithTracker(tracker, lines, ids) == "/srv/app/app",
                  "P2-1 reflow: shrinking width 380->260 does not replay cd app");

            reflowTerm.resize(900, 400);
            QCoreApplication::processEvents();
            lines = reflowTerm.recentPrimaryLinesWithIds(12, &ids);
            check(SshPathResolver::resolvePathWithTracker(tracker, lines, ids) == "/srv/app/app",
                  "P2-1 reflow: expanding width back to 900 does not replay cd app");
        }

        {
            QKxTermItem term;
            term.updateTermSize(16, 90);
            term.parse("\033[2J\033[Hhello\r\n\r\n[root@r app]# cd app\r\n[root@r app]# ");
            SshPathResolver::PathTrackerState tracker;
            tracker.currentPath = "/srv/app";
            QVector<qint64> ids;
            auto probe = [&]() {
                const QStringList lines = term.recentPrimaryLinesWithIds(12, &ids);
                return SshPathResolver::resolvePathWithTracker(tracker, lines, ids);
            };
            check(probe() == "/srv/app/app" && ids.size() == 4 && ids.at(1) == 0,
                  "An unwritten row above cd app starts with no ID");
            const QVector<qint64> original = ids;
            for(int cols : {38, 26, 90}) {
                term.updateTermSize(16, cols);
                check(probe() == "/srv/app/app" && ids == original && probe() == "/srv/app/app",
                      "Blank rows preserve identity and repeated reflow probes do not replay cd");
            }
            term.parse("\033[2;1Hredrawn\033[4;1H[root@r app]# ");
            check(probe() == "/srv/app/app" && ids.at(1) > ids.last() && probe() == "/srv/app/app",
                  "A newly drawn row above the cursor cannot reset the consumed range");
            term.parse("cd app\r\n[root@r app]# ");
            check(probe() == "/srv/app/app/app" && probe() == "/srv/app/app/app",
                  "A redraw above the current prompt does not consume its future command");
        }

        {
            SshPathResolver::PathTrackerState tracker;
            tracker.currentPath = "/srv/app";
            check(SshPathResolver::resolvePathWithTracker(tracker,
                      {"[root@r app]# cd /backup/app", "[root@r app]# "}, {1, 2}) == "/backup/app",
                  "Change to another directory with the same basename");
            check(SshPathResolver::resolvePathWithTracker(tracker,
                      {"[root@r app]# cd -", "/srv/app", "[root@r app]# "}, {2, 3, 4}) == "/srv/app"
                  && tracker.prevPath == "/backup/app",
                  "cd - accepts the printed previous path with identical basenames");
            check(SshPathResolver::resolvePathWithTracker(tracker,
                      {"[root@r app]# cd -", "/other/app", "[root@r app]# "}, {4, 5, 6}) == "/srv/app",
                  "Unexpected output cannot confirm a same-basename cd -");
            check(SshPathResolver::resolvePathWithTracker(tracker,
                      {"[root@r app]# cd -", "/backup/app", "bash: cd: Permission denied", "[root@r app]# "},
                      {6, 7, 8, 9}) == "/srv/app" && tracker.prevPath == "/backup/app",
                  "An explicit failure overrides a matching printed path");
            check(SshPathResolver::resolvePathWithTracker(tracker,
                      {"[root@r app]# cd -", "/backup/app", "[root@r app]# "}, {9, 10, 11}) == "/backup/app"
                  && tracker.prevPath == "/srv/app",
                  "The second successful cd - toggles back after failed attempts");
        }

        // P2-2: Cross-probe `cd -` must preserve previous working directory even when earlier
        // lines were skipped by the logical-line anchor.
        {
            QKxTermItem cdDashTerm;
            cdDashTerm.resize(800, 400);
            SshPathResolver::PathTrackerState tracker;

            cdDashTerm.parse("\033[2J\033[H[root@r ~]# cd /srv/one\r\n[root@r one]# ");
            QVector<qint64> ids;
            QStringList lines = cdDashTerm.recentPrimaryLinesWithIds(12, &ids);
            check(SshPathResolver::resolvePathWithTracker(tracker, lines, ids) == "/srv/one",
                  "P2-2: probe 1 resolves cd /srv/one");

            cdDashTerm.parse("cd /srv/two\r\n[root@r two]# ");
            lines = cdDashTerm.recentPrimaryLinesWithIds(12, &ids);
            check(SshPathResolver::resolvePathWithTracker(tracker, lines, ids) == "/srv/two",
                  "P2-2: probe 2 resolves cd /srv/two and records /srv/one as prevPath");

            cdDashTerm.parse("cd -\r\n/srv/one\r\n[root@r one]# ");
            lines = cdDashTerm.recentPrimaryLinesWithIds(12, &ids);
            check(SshPathResolver::resolvePathWithTracker(tracker, lines, ids) == "/srv/one",
                  "P2-2: probe 3 resolves cd - back to /srv/one across skipped history");

            // Repeated probe stays /srv/one
            lines = cdDashTerm.recentPrimaryLinesWithIds(12, &ids);
            check(SshPathResolver::resolvePathWithTracker(tracker, lines, ids) == "/srv/one",
                  "P2-2: repeated probe after cd - stays /srv/one");

            // Second cd - toggles back to /srv/two
            cdDashTerm.parse("cd -\r\n/srv/two\r\n[root@r two]# ");
            lines = cdDashTerm.recentPrimaryLinesWithIds(12, &ids);
            check(SshPathResolver::resolvePathWithTracker(tracker, lines, ids) == "/srv/two",
                  "P2-2: second cd - toggles back to /srv/two");
        }

        // DECCKM (application cursor keys) is kept on by zsh/oh-my-zsh at an idle prompt;
        // primary screen reading and prompt-probe gating must use !isAltScreen(), not !appMode().
        term.parse("\033[?1h\033[2J\033[Hskdong ~/work/repo 11:04 > ");
        check(term.appMode() && !term.isAltScreen(),
              "P2-4: DECCKM sets appMode=true while keeping isAltScreen=false on primary screen");
        check(SshPathResolver::resolvePathFromScreenLines(QString(), term.recentPrimaryLines(6)) == "~/work/repo",
              "recentPrimaryLines still reads primary screen while DECCKM is enabled (zsh)");
        check(SshPathResolver::parsePromptLinePath(term.currentCursorLineText()) == "~/work/repo",
              "currentCursorLineText still reads primary screen while DECCKM is enabled (zsh)");
        term.parse("\033[?1l");

        term.parse("\033[2J\033[Hroot@box:/opt/deploy# ");
        QString curLine = term.currentCursorLineText();
        check(SshPathResolver::parsePromptLinePath(curLine) == "/opt/deploy",
              "currentCursorLineText extracts live prompt path");

        // Alt screen (e.g. vim) returns empty cursor line so TUI text is never misread as prompt
        term.parse("\033[?1049hroot@box:/fake/vim/line# ");
        check(term.currentCursorLineText().isEmpty(),
              "Alt-screen returns empty cursor line");

        // OSC 7 with embedded control character (e.g. %0a newline) is rejected
        lastPath.clear();
        term.parse("\033]7;file:///tmp/bad%0aline\007");
        check(lastPath.isEmpty(),
              "OSC 7 containing decoded control character is rejected");
    }

    // 4. Shell-safe cd command construction (prevents injection & supports spaces/quotes)
    check(SshPathResolver::buildSafeCdCommand("~") == "cd ~",
          "buildSafeCdCommand handles home");
    check(SshPathResolver::buildSafeCdCommand("~/my work") == "cd ~/'my work'",
          "buildSafeCdCommand preserves tilde expansion and quotes spaces");
    check(SshPathResolver::buildSafeCdCommand("/opt/it's a dir") == "cd '/opt/it'\\''s a dir'",
          "buildSafeCdCommand escapes single quotes safely");
    check(SshPathResolver::buildSafeCdCommand("/tmp;rm -rf /").isEmpty(),
          "buildSafeCdCommand rejects shell metacharacters");
    check(SshPathResolver::buildSafeCdCommand("/tmp/foo`id`").isEmpty(),
          "buildSafeCdCommand rejects backtick injection");

    std::printf("test_ssh_path: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
