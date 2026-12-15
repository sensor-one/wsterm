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

        // Cursor line reading on primary screen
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
