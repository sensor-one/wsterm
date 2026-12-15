#include <QCoreApplication>
#include <QColor>
#include <QString>
#include <cstdio>

#include "qkxoutputhighlighter.h"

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

static TermLine makeLine(const QString &text, bool simulateWideCjk = false)
{
    TermLine line;
    line.t = TS_Normal;
    line.xcur = -1;
    for(int i = 0; i < text.length(); ++i) {
        const ushort ch = text.at(i).unicode();
        TermChar tc;
        tc.c = ch;
        const bool isWide = simulateWideCjk && (ch >= 0x2E80);
        tc.count = isWide ? 2 : 1;
        line.cs.append(tc);
        if(isWide) {
            TermChar pad;
            pad.c = 0;
            pad.count = 0;
            line.cs.append(pad);
        }
    }
    return line;
}

static int findCellForTextOffset(const TermLine &line, const QString &text, int offset)
{
    int cur = 0;
    for(int i = 0; i < line.cs.size(); ++i) {
        const TermChar &tc = line.cs.at(i);
        if(tc.count <= 0) {
            continue;
        }
        if(cur == offset) {
            return i;
        }
        cur++;
    }
    Q_UNUSED(text);
    return -1;
}

static bool spanHasColor(const TermLine &line, const QString &text, const QString &substr,
                         const QColor &expected, bool expectBold = false)
{
    const int pos = text.indexOf(substr);
    if(pos < 0) {
        return false;
    }
    const unsigned int expectedRgb = static_cast<unsigned int>(expected.rgb());
    for(int k = 0; k < substr.length(); ++k) {
        const int cellIdx = findCellForTextOffset(line, text, pos + k);
        if(cellIdx < 0 || cellIdx >= line.cs.size()) {
            return false;
        }
        const TermChar &tc = line.cs.at(cellIdx);
        if(tc.attr.fg.type != TermColor::CT_Truecolor || tc.attr.fg.color != expectedRgb) {
            return false;
        }
        if(expectBold && !(tc.attr.flags & TermAttributes::AF_Bold)) {
            return false;
        }
    }
    return true;
}

static bool spanIsDefault(const TermLine &line, const QString &text, const QString &substr)
{
    const int pos = text.indexOf(substr);
    if(pos < 0) {
        return false;
    }
    for(int k = 0; k < substr.length(); ++k) {
        const int cellIdx = findCellForTextOffset(line, text, pos + k);
        if(cellIdx < 0 || cellIdx >= line.cs.size()) {
            return false;
        }
        if(!line.cs.at(cellIdx).attr.fg.isDefault()) {
            return false;
        }
    }
    return true;
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    const QKxOutputHighlighter &hl = QKxOutputHighlighter::sharedInstance();

    // 0. All built-in regex rules must compile validly
    {
        const QVector<QKxOutputHighlighter::Rule> &rules = hl.rules();
        check(!rules.isEmpty(), "Default highlighter rules are non-empty");
        for(int i = 0; i < rules.size(); ++i) {
            check(rules.at(i).pattern.isValid(), "Built-in highlighter regex is valid");
        }
    }

    // 1. Mixed log line: timestamp, log levels, IP:port, URL, path, units
    {
        const QString s = QStringLiteral(
            "2026-12-15 13:58:02 [ERROR] 192.168.1.10:8080 GET https://api.example.com/error/ok -> /var/log/error.log 128MB 99.5%");
        TermLine line = makeLine(s);
        hl.highlightLine(line, true);

        check(spanHasColor(line, s, QStringLiteral("2026-12-15 13:58:02"), QColor("#56D4DD")),
              "ISO datetime highlighted cyan on dark background");
        check(spanHasColor(line, s, QStringLiteral("ERROR"), QColor("#FF6B6B"), true),
              "ERROR highlighted bold red");
        check(spanHasColor(line, s, QStringLiteral("192.168.1.10:8080"), QColor("#C792EA")),
              "IPv4:port highlighted purple");
        check(spanHasColor(line, s, QStringLiteral("https://api.example.com/error/ok"), QColor("#6CB6FF")),
              "URL stays cohesive sky-blue without keyword fragmentation");
        check(spanHasColor(line, s, QStringLiteral("/var/log/error.log"), QColor("#E5C07B")),
              "Unix path stays cohesive gold without keyword fragmentation");
        check(spanHasColor(line, s, QStringLiteral("128MB"), QColor("#F4A261")),
              "Unit-bearing size 128MB highlighted orange");
        check(spanHasColor(line, s, QStringLiteral("99.5%"), QColor("#F4A261")),
              "Percentage 99.5% highlighted orange");
        check(spanIsDefault(line, s, QStringLiteral("GET")),
              "Ordinary word GET remains default foreground");
    }

    // 2. Light background adaptive colors
    {
        const QString s = QStringLiteral("Dec 15 13:58:02 host WARN active OK INFO 120ms 0x1a2b");
        TermLine line = makeLine(s);
        hl.highlightLine(line, false);

        check(spanHasColor(line, s, QStringLiteral("Dec 15 13:58:02"), QColor("#0E7490")),
              "Syslog timestamp uses light-background cyan");
        check(spanHasColor(line, s, QStringLiteral("WARN"), QColor("#9A6700")),
              "WARN uses light-background amber");
        check(spanHasColor(line, s, QStringLiteral("active"), QColor("#1A7F37")),
              "active uses light-background green");
        check(spanHasColor(line, s, QStringLiteral("OK"), QColor("#1A7F37")),
              "OK uses light-background green");
        check(spanHasColor(line, s, QStringLiteral("INFO"), QColor("#0969DA")),
              "INFO uses light-background blue");
        check(spanHasColor(line, s, QStringLiteral("120ms"), QColor("#BC4C00")),
              "120ms uses light-background orange");
        check(spanHasColor(line, s, QStringLiteral("0x1a2b"), QColor("#BC4C00")),
              "Hex 0x1a2b uses light-background orange");
    }

    // 3. All-letter hex MAC, IPv6, standalone time, and C++ std::vector safety
    {
        const QString s = QStringLiteral("mac aa:bb:cc:dd:ee:ff ipv6 fe80::1/64 loop ::1 time 13:58:02.456 cpp std::vector");
        TermLine line = makeLine(s);
        hl.highlightLine(line, true);

        check(spanHasColor(line, s, QStringLiteral("aa:bb:cc:dd:ee:ff"), QColor("#C792EA")),
              "All-letter hex MAC address highlighted purple");
        check(spanHasColor(line, s, QStringLiteral("fe80::1/64"), QColor("#C792EA")),
              "IPv6 CIDR highlighted purple");
        check(spanHasColor(line, s, QStringLiteral("::1"), QColor("#C792EA")),
              "IPv6 loopback ::1 highlighted purple");
        check(spanHasColor(line, s, QStringLiteral("13:58:02.456"), QColor("#56D4DD")),
              "Standalone HH:MM:SS.ms highlighted cyan");
        check(spanIsDefault(line, s, QStringLiteral("std::vector")),
              "C++ scope operator std::vector is NOT falsely highlighted as IPv6");
    }

    // 4. Preserve existing server ANSI colors and reversed selection cells
    {
        const QString s = QStringLiteral("ERROR 192.168.0.1 13:58:02");
        TermLine line = makeLine(s);
        // Mark "ERROR" as server-colored (ANSI index 2 green)
        for(int i = 0; i < 5; ++i) {
            line.cs[i].attr.fg.type = TermColor::CT_Indexed;
            line.cs[i].attr.fg.color = 2;
        }
        // Mark "192.168.0.1" as reversed (selection)
        const int ipPos = s.indexOf(QStringLiteral("192.168.0.1"));
        for(int i = ipPos; i < ipPos + 11; ++i) {
            line.cs[i].attr.flags |= TermAttributes::AF_Reverse;
        }

        hl.highlightLine(line, true);

        check(line.cs[0].attr.fg.type == TermColor::CT_Indexed && line.cs[0].attr.fg.color == 2,
              "Existing server ANSI foreground color is preserved");
        check(line.cs[ipPos].attr.fg.isDefault(),
              "Reversed selection cell is NOT modified");
        check(spanHasColor(line, s, QStringLiteral("13:58:02"), QColor("#56D4DD")),
              "Uncolored timestamp on same line is still highlighted");
    }

    // 5. Wide CJK characters + Chinese ls -l date (time & year) + exact cell alignment
    {
        const QString s = QString::fromUtf8("\xE6\x97\xB6\xE9\x97\xB4 12\xE6\x9C\x88 15 13:58 12\xE6\x9C\x88 15  2025 \xE9\x94\x99\xE8\xAF\xAF ERROR");
        TermLine line = makeLine(s, true);
        hl.highlightLine(line, true);

        check(spanHasColor(line, s, QString::fromUtf8("12\xE6\x9C\x88 15 13:58"), QColor("#56D4DD")),
              "Chinese ls -l date+time aligned and highlighted accurately with wide CJK cells");
        check(spanHasColor(line, s, QString::fromUtf8("12\xE6\x9C\x88 15  2025"), QColor("#56D4DD")),
              "Chinese ls -l date+year aligned and highlighted accurately with wide CJK cells");
        check(spanHasColor(line, s, QStringLiteral("ERROR"), QColor("#FF6B6B"), true),
              "ERROR after wide CJK characters aligned and highlighted accurately");
        check(spanIsDefault(line, s, QString::fromUtf8("\xE6\x97\xB6\xE9\x97\xB4")),
              "Preceding CJK characters remain default color");
    }

    std::printf("test_output_highlighter: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
