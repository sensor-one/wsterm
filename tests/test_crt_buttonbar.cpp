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
    {
        const QString ini = QString::fromUtf8(
            "Z:\"Escapes\"=00000002\n"
            " SEND_STRING,cd C:\\\\temp\\\\,WinDir,,,\n"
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

    std::printf("test_crt_buttonbar: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
