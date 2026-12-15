#include <QCoreApplication>
#include <QTemporaryDir>
#include <QFile>
#include <QTextCodec>
#include <cstdio>

#include "qwocrtbuttonbarparser.h"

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
    QCoreApplication app(argc, argv);

    // 1. Standard SecureCRT ButtonBarV4.ini with multiple bars, commas, pauses, escapes, colors, non-SEND
    {
        const QString ini = QString::fromUtf8(
            "S:\"Current Button Bar\"=Network\r\n"
            "Z:\"Default\"=00000004\r\n"
            " SEND,ls -la\\r,ll,00000000,,,0,4,\r\n"
            " SEND,\\003,Ctrl+C,00ff0000,,,0,0,\r\n"
            " SEND,echo \"a\\,b\"\\r,Comma\\,Btn,004ec9b0,,,0,0,\r\n"
            " MENU_CLEAR_SCREEN_AND_SCROLLBACK,,Clear,,,,\r\n"
            "Z:\"网络设备\"=00000003\r\n"
            " SEND,conf t\\r\\pinterface g0/0\\r\\p\\psh run\\r,配置接口,,,0,7,\r\n"
            " SEND,ping ,Ping,,,0,0,\r\n"
            " RUN,notepad.exe,Notepad,,,0,0,\r\n"
            "D:\"Show Button Bar\"=00000001\r\n"
        );

        CrtButtonBarParseResult res = CrtButtonBarParser::parseText(ini);
        check(res.ok, "parseText succeeds");
        check(res.groups.size() == 2, "parsed 2 groups");
        check(res.groups[0] == "Default" && res.groups[1] == QString::fromUtf8("网络设备"), "group names preserved including UTF-8 Chinese");
        check(res.buttons.size() == 5, "parsed 5 SEND buttons");
        check(res.skippedNonSend == 2, "skipped 2 non-SEND buttons (MENU and RUN)");

        // Button 0: ls -la\r -> appendEnter=true, default color 00000000 ignored
        check(res.buttons[0].group == "Default", "btn0 group");
        check(res.buttons[0].label == "ll", "btn0 label");
        check(res.buttons[0].command == "ls -la", "btn0 command stripped trailing \\r");
        check(res.buttons[0].appendEnter == true, "btn0 appendEnter=true");
        check(res.buttons[0].color.isEmpty(), "btn0 ignores default 00000000 color");

        // Button 1: \003 -> \x03, appendEnter=false, red color #ff0000
        check(res.buttons[1].label == "Ctrl+C", "btn1 label");
        check(res.buttons[1].command == "\\x03", "btn1 octal \\003 converted to \\x03");
        check(res.buttons[1].appendEnter == false, "btn1 appendEnter=false");
        check(res.buttons[1].color == "#ff0000", "btn1 color parsed as #ff0000");

        // Button 2: escaped comma in both command and label + custom accent color
        check(res.buttons[2].command == "echo \"a,b\"", "btn2 escaped comma unescaped in command");
        check(res.buttons[2].label == "Comma,Btn", "btn2 escaped comma unescaped in label");
        check(res.buttons[2].color == "#4ec9b0", "btn2 custom color parsed");
        check(res.buttons[2].appendEnter == true, "btn2 appendEnter=true");

        // Button 3: multi-line with \p and \p\p pauses -> @delay 1 and @delay 2
        check(res.buttons[3].group == QString::fromUtf8("网络设备"), "btn3 Chinese group");
        check(res.buttons[3].label == QString::fromUtf8("配置接口"), "btn3 Chinese label");
        check(res.buttons[3].command == "conf t\n@delay 1\ninterface g0/0\n@delay 2\nsh run", "btn3 pauses converted to @delay lines");
        check(res.buttons[3].appendEnter == true, "btn3 appendEnter=true");

        // Button 4: trailing space without \r -> appendEnter=false
        check(res.buttons[4].command == "ping ", "btn4 preserves trailing space");
        check(res.buttons[4].appendEnter == false, "btn4 appendEnter=false");
    }

    // 2. Escaped backslash before comma delimiter + \e + \033 + SEND_STRING
    //    In real SecureCRT INI files, literal \ in GUI (\\) is serialized as \\\\ (4 backslashes).
    {
        const QString ini = QString::fromUtf8(
            "Z:\"Escapes\"=00000002\n"
            " SEND_STRING,cd C:\\\\\\\\temp\\\\\\\\,WinDir,,,\n"
            " SEND,\\e[A\\033\\tfoo\\r\\n,EscKey,,,\n"
        );
        CrtButtonBarParseResult res = CrtButtonBarParser::parseText(ini);
        check(res.buttons.size() == 2, "SEND_STRING and SEND both parsed");
        check(res.buttons[0].command == "cd C:\\\\temp\\\\", "trailing escaped backslash does not eat comma delimiter");
        check(res.buttons[0].label == "WinDir", "label after trailing backslash intact");
        check(res.buttons[0].appendEnter == false, "no trailing CR -> appendEnter=false");
        check(res.buttons[1].command == "\\x1b[A\\x1b\\tfoo", "\\e and \\033 converted to \\x1b, \\r\\n consumed as single Enter");
        check(res.buttons[1].appendEnter == true, "\\r\\n sets appendEnter=true");
    }

    // 3. Encoding detection: UTF-8 BOM, UTF-16LE BOM, and GB18030
    {
        QTemporaryDir tmp;
        check(tmp.isValid(), "temp dir valid");

        const QString sample = QString::fromUtf8("Z:\"中文分组\"=00000001\r\n SEND,pwd\\r,查看路径,,,\r\n");

        // UTF-8 with BOM
        QString utf8BomPath = tmp.filePath("utf8bom.ini");
        {
            QFile f(utf8BomPath);
            f.open(QIODevice::WriteOnly);
            f.write("\xEF\xBB\xBF", 3);
            f.write(sample.toUtf8());
        }
        CrtButtonBarParseResult r1 = CrtButtonBarParser::parseFile(utf8BomPath);
        check(r1.ok && r1.buttons.size() == 1 && r1.buttons[0].group == QString::fromUtf8("中文分组")
              && r1.buttons[0].label == QString::fromUtf8("查看路径"), "UTF-8 BOM file parsed");

        // GB18030 legacy Windows CRT file
        if(QTextCodec *gb = QTextCodec::codecForName("GB18030")) {
            QString gbkPath = tmp.filePath("gbk.ini");
            {
                QFile f(gbkPath);
                f.open(QIODevice::WriteOnly);
                f.write(gb->fromUnicode(sample));
            }
            CrtButtonBarParseResult r2 = CrtButtonBarParser::parseFile(gbkPath);
            check(r2.ok && r2.buttons.size() == 1 && r2.buttons[0].group == QString::fromUtf8("中文分组")
                  && r2.buttons[0].label == QString::fromUtf8("查看路径"), "GB18030 file parsed");
        }
    }

    // 4. Real SecureCRT ButtonBarV4.ini doubled-backslash format (\\r, \\n, \\p, \\t, \\e, \\b, \\003, \\\\)
    //    plus end-to-end verification of buildCommandSteps() payloads and delays!
    {
        const QString realIni = QString::fromUtf8(
            "Z:\"RealCRT\"=00000008\r\n"
            " SEND,sh ip int br\\\\r,ip br,,,0,4,\r\n"
            " SEND,enable\\\\r\\\\ppassword\\\\r,Enable,,,0,0,\r\n"
            " SEND,conf t\\\\n\\\\p\\\\pinterface g0/0\\\\r\\\\psh run\\\\r,MultiDelay,,,0,0,\r\n"
            " SEND,\\\\003,CtrlC,,,0,0,\r\n"
            " SEND,y\\\\pconfirm\\\\r,InlinePause,,,0,0,\r\n"
            " SEND,cmd\\\\r\\\\p\\\\r,PauseThenEnter,,,0,0,\r\n"
            " SEND,cmd\\\\r\\\\r,DoubleEnter,,,0,0,\r\n"
            " SEND,\\\\e[A\\\\b\\\\tfoo\\\\r\\\\n,Specials,,,0,0,\r\n"
        );
        CrtButtonBarParseResult res = CrtButtonBarParser::parseText(realIni);
        check(res.ok && res.buttons.size() == 8, "real SecureCRT doubled-backslash INI parsed all 8 buttons");

        // 4.0: sh ip int br\\r -> "sh ip int br", appendEnter=true -> single step "sh ip int br\r"
        check(res.buttons[0].command == "sh ip int br" && res.buttons[0].appendEnter,
              "real CRT \\\\r stripped and sets appendEnter=true");
        auto s0 = CrtButtonBarParser::buildCommandSteps(res.buttons[0].command, res.buttons[0].appendEnter, res.buttons[0].parseEscapes);
        check(s0.size() == 1 && s0[0].delayMs == 0 && s0[0].payload == QByteArray("sh ip int br\r"),
              "real CRT \\\\r builds exact CR payload");

        // 4.1: enable\\r\\ppassword\\r -> "enable\n@delay 1\npassword" -> [(0, "enable\r"), (1000, "password\r")]
        check(res.buttons[1].command == "enable\n@delay 1\npassword" && res.buttons[1].appendEnter,
              "real CRT \\\\r\\\\p converted to @delay 1");
        auto s1 = CrtButtonBarParser::buildCommandSteps(res.buttons[1].command, res.buttons[1].appendEnter, res.buttons[1].parseEscapes);
        check(s1.size() == 2 && s1[0].delayMs == 0 && s1[0].payload == QByteArray("enable\r")
              && s1[1].delayMs == 1000 && s1[1].payload == QByteArray("password\r"),
              "real CRT \\\\r\\\\p builds 2 timed steps with 1000ms delay");

        // 4.2: conf t\\n\\p\\pinterface g0/0\\r\\psh run\\r -> 3 timed steps (0ms, 2000ms, 1000ms)
        check(res.buttons[2].command == "conf t\n@delay 2\ninterface g0/0\n@delay 1\nsh run" && res.buttons[2].appendEnter,
              "real CRT \\\\n and \\\\p\\\\p converted to @delay 2 and @delay 1");
        auto s2 = CrtButtonBarParser::buildCommandSteps(res.buttons[2].command, res.buttons[2].appendEnter, res.buttons[2].parseEscapes);
        check(s2.size() == 3
              && s2[0].delayMs == 0 && s2[0].payload == QByteArray("conf t\r")
              && s2[1].delayMs == 2000 && s2[1].payload == QByteArray("interface g0/0\r")
              && s2[2].delayMs == 1000 && s2[2].payload == QByteArray("sh run\r"),
              "real CRT multi-delay sequence executes exact payloads and 2s/1s delays");

        // 4.3: \\003 -> \x03 -> raw 0x03 byte
        check(res.buttons[3].command == "\\x03" && !res.buttons[3].appendEnter,
              "real CRT \\\\003 converted to \\x03");
        auto s3 = CrtButtonBarParser::buildCommandSteps(res.buttons[3].command, res.buttons[3].appendEnter, res.buttons[3].parseEscapes);
        check(s3.size() == 1 && s3[0].delayMs == 0 && s3[0].payload == QByteArray("\x03", 1),
              "real CRT \\\\003 sends exact Ctrl+C byte");

        // 4.4: y\\pconfirm\\r (inline pause WITHOUT preceding CR!) -> [(0, "y"), (1000, "confirm\r")]
        check(res.buttons[4].command == "y\\pconfirm" && res.buttons[4].appendEnter && res.buttons[4].crtEscapes,
              "real CRT mid-line \\\\p without CR kept as inline \\p with crtEscapes=true");
        auto s4 = CrtButtonBarParser::buildCommandSteps(res.buttons[4].command, res.buttons[4].appendEnter, res.buttons[4].parseEscapes, res.buttons[4].crtEscapes);
        check(s4.size() == 2
              && s4[0].delayMs == 0 && s4[0].payload == QByteArray("y")
              && s4[1].delayMs == 1000 && s4[1].payload == QByteArray("confirm\r"),
              "inline \\p sends 'y' without spurious CR, waits 1s, then sends 'confirm\\r'");

        // 4.5: cmd\\r\\p\\r -> [(0, "cmd\r"), (1000, "\r")]
        auto s5 = CrtButtonBarParser::buildCommandSteps(res.buttons[5].command, res.buttons[5].appendEnter, res.buttons[5].parseEscapes, res.buttons[5].crtEscapes);
        check(s5.size() == 2
              && s5[0].delayMs == 0 && s5[0].payload == QByteArray("cmd\r")
              && s5[1].delayMs == 1000 && s5[1].payload == QByteArray("\r"),
              "real CRT cmd\\\\r\\\\p\\\\r preserves Enter after 1s pause");

        // 4.6: cmd\\r\\r -> single step "cmd\r\r"
        auto s6 = CrtButtonBarParser::buildCommandSteps(res.buttons[6].command, res.buttons[6].appendEnter, res.buttons[6].parseEscapes, res.buttons[6].crtEscapes);
        check(s6.size() == 1 && s6[0].delayMs == 0 && s6[0].payload == QByteArray("cmd\r\r"),
              "real CRT cmd\\\\r\\\\r sends two CRs");

        // 4.7: \\e[A\\b\\tfoo\\r\\n -> "\x1b[A\x08\tfoo\r"
        auto s7 = CrtButtonBarParser::buildCommandSteps(res.buttons[7].command, res.buttons[7].appendEnter, res.buttons[7].parseEscapes, res.buttons[7].crtEscapes);
        check(s7.size() == 1 && s7[0].delayMs == 0 && s7[0].payload == QByteArray("\x1b[A\x08\tfoo\r"),
              "real CRT \\\\e, \\\\b, \\\\t, \\\\r\\\\n decoded accurately");

        // 4.8: Manual CRT-style typing with crtEscapes=true (enable\r\p\ppass\r, appendEnter=false)
        auto sManual = CrtButtonBarParser::buildCommandSteps(QStringLiteral("enable\\r\\p\\ppass\\r"), false, true, true);
        check(sManual.size() == 2
              && sManual[0].delayMs == 0 && sManual[0].payload == QByteArray("enable\r")
              && sManual[1].delayMs == 2000 && sManual[1].payload == QByteArray("pass\r"),
              "manual CRT-style \\r\\p\\p works when crtEscapes=true");
    }

    // 5. Regression P1-2 & P2-2: Legacy quick command compatibility (no extra CR & no unintended \p/\b/octal)
    {
        // P1-2a: "pwd\n" with appendEnter=true must send "pwd\r" (NOT "pwd\r\r")
        auto sTrailNl = CrtButtonBarParser::buildCommandSteps(QStringLiteral("pwd\n"), true, true, false);
        check(sTrailNl.size() == 1 && sTrailNl[0].delayMs == 0 && sTrailNl[0].payload == QByteArray("pwd\r"),
              "P1-2: trailing newline with appendEnter=true does NOT send duplicate CR");

        // P1-2b: "pwd\n@delay 2" with appendEnter=false must send "pwd" WITHOUT CR
        auto sTrailDelay = CrtButtonBarParser::buildCommandSteps(QStringLiteral("pwd\n@delay 2"), false, true, false);
        check(sTrailDelay.size() == 1 && sTrailDelay[0].delayMs == 0 && sTrailDelay[0].payload == QByteArray("pwd"),
              "P1-2: trailing @delay with appendEnter=false does NOT append unexpected CR");

        // P2-2a: legacy command "type C:\projects\bin" (crtEscapes=false) preserves \p and \b literally
        auto sWinPath = CrtButtonBarParser::buildCommandSteps(QStringLiteral("type C:\\projects\\bin"), true, true, false);
        check(sWinPath.size() == 1 && sWinPath[0].delayMs == 0
              && sWinPath[0].payload == QByteArray("type C:\\projects\\bin\r"),
              "P2-2: legacy Windows path with \\p and \\b is NOT mangled when crtEscapes=false");

        // P2-2b: legacy command "show \123" (crtEscapes=false) preserves \123 literally
        auto sOctal = CrtButtonBarParser::buildCommandSteps(QStringLiteral("show \\123"), true, true, false);
        check(sOctal.size() == 1 && sOctal[0].delayMs == 0
              && sOctal[0].payload == QByteArray("show \\123\r"),
              "P2-2: legacy \\123 is NOT converted to 'S' when crtEscapes=false");

        // P1-3: SecureCRT y\p\r and y\p\p\r MUST send exactly ONE CR after the pause (NOT 0D 0D!)
        const QString p13Ini = QString::fromUtf8(
            "Z:\"P13\"=00000002\r\n"
            " SEND,y\\\\p\\\\r,OnePauseCr,,,\r\n"
            " SEND,y\\\\p\\\\p\\\\r,TwoPauseCr,,,\r\n"
        );
        CrtButtonBarParseResult r13 = CrtButtonBarParser::parseText(p13Ini);
        check(r13.ok && r13.buttons.size() == 2, "P1-3: parsed y\\p\\r and y\\p\\p\\r");
        auto sYpr = CrtButtonBarParser::buildCommandSteps(
            r13.buttons[0].command, r13.buttons[0].appendEnter, r13.buttons[0].parseEscapes, r13.buttons[0].crtEscapes);
        check(sYpr.size() == 2
              && sYpr[0].delayMs == 0 && sYpr[0].payload == QByteArray("y")
              && sYpr[1].delayMs == 1000 && sYpr[1].payload == QByteArray("\r"),
              "P1-3: y\\p\\r sends 'y', waits 1000ms, then sends exactly ONE CR (0x0D)");
        auto sYppr = CrtButtonBarParser::buildCommandSteps(
            r13.buttons[1].command, r13.buttons[1].appendEnter, r13.buttons[1].parseEscapes, r13.buttons[1].crtEscapes);
        check(sYppr.size() == 2
              && sYppr[0].delayMs == 0 && sYppr[0].payload == QByteArray("y")
              && sYppr[1].delayMs == 2000 && sYppr[1].payload == QByteArray("\r"),
              "P1-3: y\\p\\p\\r sends 'y', waits 2000ms, then sends exactly ONE CR (0x0D)");
    }

    std::printf("test_crt_buttonbar: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
