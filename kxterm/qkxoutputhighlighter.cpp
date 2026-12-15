/*******************************************************************************************
*
* Copyright (C) 2022 Guangzhou AoYiDuo Network Technology Co.,Ltd. All Rights Reserved.
*
* Contact: http://www.aoyiduo.com
*
*   this file is used under the terms of the Apache License, Version 2.0
* more information follow the website: https://www.apache.org/licenses/LICENSE-2.0.txt
*
*******************************************************************************************/

#include "qkxoutputhighlighter.h"

namespace {

static const int kMaxHighlightLineChars = 2048;

inline bool isCellHighlightable(const TermChar &tc)
{
    if(tc.count <= 0 || tc.c == 0 || tc.graphic) {
        return false;
    }
    if(!tc.attr.fg.isDefault() || !tc.attr.bg.isDefault()) {
        return false;
    }
    const unsigned int blockedMask = TermAttributes::AF_Reverse | TermAttributes::AF_Invisible;
    if(tc.attr.flags & blockedMask) {
        return false;
    }
    return true;
}

} // namespace

QKxOutputHighlighter::QKxOutputHighlighter()
    : m_rules(buildDefaultRules())
{
}

const QKxOutputHighlighter &QKxOutputHighlighter::sharedInstance()
{
    static const QKxOutputHighlighter instance;
    return instance;
}

QVector<QKxOutputHighlighter::Rule> QKxOutputHighlighter::buildDefaultRules()
{
    QVector<Rule> rules;
    rules.reserve(10);

    auto makeRe = [](const QString &pat, bool caseInsensitive) {
        QRegularExpression::PatternOptions opts = QRegularExpression::OptimizeOnFirstUsageOption;
        if(caseInsensitive) {
            opts |= QRegularExpression::CaseInsensitiveOption;
        }
        return QRegularExpression(pat, opts);
    };

    // 1. URLs (http/https/ftp/ssh/ws/wss) — highest priority so paths/keywords inside URLs stay cohesive
    rules.append(Rule(
        makeRe(QStringLiteral("\\b(?:https?|ftp|ssh|wss?)://[^\\s\"'<>()\\[\\]{}]+"), true),
        QColor(QStringLiteral("#6CB6FF")),
        QColor(QStringLiteral("#0969DA")),
        false,
        PF_UrlProto));

    // 2. Full dates & date-times (ISO 8601, Nginx/Apache, Syslog/ls -l, localized Chinese ls -l)
    // Placed before Unix paths so "15/Dec/2026:13:58:02" and "2026/12/15" are matched as dates.
    rules.append(Rule(
        makeRe(QStringLiteral(
            "\\b\\d{4}[-/]\\d{2}[-/]\\d{2}(?:[T ]\\d{2}:\\d{2}(?::\\d{2}(?:[.,]\\d{1,9})?)?(?:Z|[+-]\\d{2}:?\\d{2})?)?\\b"
            "|\\b\\d{2}/(?:Jan|Feb|Mar|Apr|May|Jun|Jul|Aug|Sep|Oct|Nov|Dec)/\\d{4}:\\d{2}:\\d{2}:\\d{2}(?:\\s?[+-]\\d{4})?\\b"
            "|\\b(?:Jan|Feb|Mar|Apr|May|Jun|Jul|Aug|Sep|Oct|Nov|Dec)\\s+\\d{1,2}\\s+(?:\\d{2}:\\d{2}(?::\\d{2}(?:[.,]\\d{1,6})?)?|\\d{4})\\b"
            "|\\b\\d{1,2}\\x{6708}\\s*\\d{1,2}(?:\\x{65E5}|\\s+(?:\\d{2}:\\d{2}(?::\\d{2})?|\\d{4})\\b)"),
            false),
        QColor(QStringLiteral("#56D4DD")),
        QColor(QStringLiteral("#0E7490")),
        false,
        PF_Digit));

    // 3. MAC addresses & IPv4/IPv6 (evaluated before standalone HH:MM:SS and Unix paths)
    //    Covers: colon/hyphen MAC (incl. all-alpha aa-bb-cc-dd-ee-ff), IPv4 (+CIDR/:port),
    //    full 8-group IPv6, compressed IPv6 (with ::), and standalone unspecified "::" (with optional CIDR).
    rules.append(Rule(
        makeRe(QStringLiteral(
            "(?<![:\\da-fA-F-])(?:[0-9a-fA-F]{2}[:-]){5}[0-9a-fA-F]{2}(?![:\\da-fA-F-])"
            "|\\b(?:(?:25[0-5]|2[0-4]\\d|1?\\d?\\d)\\.){3}(?:25[0-5]|2[0-4]\\d|1?\\d?\\d)(?:(?:/\\d{1,2})|(?::\\d{1,5}))?\\b"
            "|(?<![A-Za-z0-9_:])(?:[0-9a-fA-F]{1,4}:){7}[0-9a-fA-F]{1,4}(?:/\\d{1,3})?(?![A-Za-z0-9_:])"
            "|(?<![A-Za-z0-9_:])(?:[0-9a-fA-F]{1,4}:){1,7}:(?:[0-9a-fA-F]{1,4}(?::[0-9a-fA-F]{1,4})*)?(?:/\\d{1,3})?(?![A-Za-z0-9_:])"
            "|(?<![A-Za-z0-9_:])::(?:[0-9a-fA-F]{1,4}(?::[0-9a-fA-F]{1,4})*)?(?:/\\d{1,3})?(?![A-Za-z0-9_:])"),
            false),
        QColor(QStringLiteral("#C792EA")),
        QColor(QStringLiteral("#8250DF")),
        false,
        PF_DigitOrColonOrDash));

    // 4. Standalone timestamps HH:MM:SS(.fractional)
    rules.append(Rule(
        makeRe(QStringLiteral("(?<![:\\da-fA-F])(?:[01]\\d|2[0-3]):[0-5]\\d:[0-5]\\d(?:[.,]\\d{1,9})?(?![:\\da-fA-F])"), false),
        QColor(QStringLiteral("#56D4DD")),
        QColor(QStringLiteral("#0E7490")),
        false,
        PF_Digit | PF_Colon));

    // 5. Unix file paths (placed before keywords so "/var/log/error.log" stays cohesive)
    rules.append(Rule(
        makeRe(QStringLiteral("(?:^|(?<=[\\s=:\"'(\\[,]))(?:~|(?:\\.\\.?))?/[A-Za-z0-9._@+-]+(?:/[A-Za-z0-9._@+-]*)*"), false),
        QColor(QStringLiteral("#E5C07B")),
        QColor(QStringLiteral("#953800")),
        false,
        PF_Slash));

    // 6. Error / failure keywords (bright red + bold)
    rules.append(Rule(
        makeRe(QStringLiteral("\\b(?:ERROR|FATAL|CRITICAL|CRIT|EXCEPTION|FAILED|FAILURE|FAIL|PANIC|DENIED|REFUSED|TIMEOUT|SEGFAULT|OOM|ERR)\\b"), true),
        QColor(QStringLiteral("#FF6B6B")),
        QColor(QStringLiteral("#CF222E")),
        true,
        PF_None));

    // 7. Warning keywords (amber yellow)
    rules.append(Rule(
        makeRe(QStringLiteral("\\b(?:WARNING|WARN|DEPRECATED|ALERT)\\b"), true),
        QColor(QStringLiteral("#F9C74F")),
        QColor(QStringLiteral("#9A6700")),
        false,
        PF_None));

    // 8. Success / active state keywords (vivid green)
    rules.append(Rule(
        makeRe(QStringLiteral("\\b(?:SUCCESS|SUCCEEDED|PASSED|ACTIVE|RUNNING|CONNECTED|ONLINE|READY|ENABLED|OK)\\b"), true),
        QColor(QStringLiteral("#6BCB77")),
        QColor(QStringLiteral("#1A7F37")),
        false,
        PF_None));

    // 9. Info / notice keywords (sky blue)
    rules.append(Rule(
        makeRe(QStringLiteral("\\b(?:INFO|NOTICE)\\b"), true),
        QColor(QStringLiteral("#6CB6FF")),
        QColor(QStringLiteral("#0969DA")),
        false,
        PF_None));

    // 10. Unit-bearing numbers, percentages, and hex literals (e.g. 128MB, 99.5%, 120ms, 0x1a2b)
    rules.append(Rule(
        makeRe(QStringLiteral(
            "\\b(?:0[xX][0-9a-fA-F]{2,}\\b"
            "|\\d+(?:\\.\\d+)?(?:%|ms|us|ns|\\x{00B5}s|KiB|MiB|GiB|TiB|KB|MB|GB|TB|PB|kB|bps|Kbps|Mbps|Gbps|Hz|kHz|MHz|GHz|[KMGT]B?)(?![A-Za-z0-9_]))"),
            false),
        QColor(QStringLiteral("#F4A261")),
        QColor(QStringLiteral("#BC4C00")),
        false,
        PF_Digit));

    return rules;
}

void QKxOutputHighlighter::highlightLine(TermLine &line, bool darkBackground) const
{
    if(m_rules.isEmpty() || line.cs.isEmpty() || line.t == TS_BottomHalf) {
        return;
    }

    QString text;
    text.reserve(line.cs.size());
    QVector<int> charToCell;
    charToCell.reserve(line.cs.size());

    bool anyHighlightable = false;
    bool hasDigit = false;
    bool hasSlash = false;
    bool hasColon = false;
    bool hasDash = false;
    int lastNonSpaceLen = 0;

    for(int cellIdx = 0; cellIdx < line.cs.size(); ++cellIdx) {
        const TermChar &tc = line.cs.at(cellIdx);
        if(tc.count <= 0) {
            continue;
        }
        if(tc.c == 0) {
            text.append(QLatin1Char(' '));
            charToCell.append(-1);
            continue;
        }
        const int startLen = text.length();
        tc.appendTo(text);
        const int endLen = text.length();
        const bool highlightable = isCellHighlightable(tc);
        if(highlightable) {
            anyHighlightable = true;
        }
        for(int k = startLen; k < endLen; ++k) {
            const QChar ch = text.at(k);
            charToCell.append(highlightable ? cellIdx : -1);
            if(ch != QLatin1Char(' ')) {
                lastNonSpaceLen = k + 1;
                if(ch >= QLatin1Char('0') && ch <= QLatin1Char('9')) {
                    hasDigit = true;
                }else if(ch == QLatin1Char('/')) {
                    hasSlash = true;
                }else if(ch == QLatin1Char(':')) {
                    hasColon = true;
                }else if(ch == QLatin1Char('-')) {
                    hasDash = true;
                }
            }
        }
    }

    if(!anyHighlightable || lastNonSpaceLen <= 0 || lastNonSpaceLen > kMaxHighlightLineChars) {
        return;
    }
    text.truncate(lastNonSpaceLen);
    charToCell.resize(lastNonSpaceLen);

    const bool hasUrlProto = hasColon && hasSlash && text.contains(QLatin1String("://"));

    QVector<bool> claimed(lastNonSpaceLen, false);

    for(int r = 0; r < m_rules.size(); ++r) {
        const Rule &rule = m_rules.at(r);
        if((rule.precheck & PF_Digit) && !hasDigit) {
            continue;
        }
        if((rule.precheck & PF_Slash) && !hasSlash) {
            continue;
        }
        if((rule.precheck & PF_Colon) && !hasColon) {
            continue;
        }
        if((rule.precheck & PF_UrlProto) && !hasUrlProto) {
            continue;
        }
        if((rule.precheck & PF_DigitOrColon) && !hasDigit && !hasColon) {
            continue;
        }
        if((rule.precheck & PF_DigitOrColonOrDash) && !hasDigit && !hasColon && !hasDash) {
            continue;
        }

        const QColor &targetClr = darkBackground ? rule.darkFg : rule.lightFg;
        if(!targetClr.isValid()) {
            continue;
        }
        const unsigned int rgb = static_cast<unsigned int>(targetClr.rgb());

        QRegularExpressionMatchIterator it = rule.pattern.globalMatch(text);
        while(it.hasNext()) {
            const QRegularExpressionMatch m = it.next();
            const int start = m.capturedStart();
            const int len = m.capturedLength();
            if(start < 0 || len <= 0 || start + len > lastNonSpaceLen) {
                continue;
            }

            // Skip if any character in this span is already claimed by a higher-priority rule
            // or if any non-space cell in this span already carries server ANSI styling/selection.
            bool ok = true;
            bool hasAnyCell = false;
            for(int pos = start; pos < start + len; ++pos) {
                if(claimed.at(pos)) {
                    ok = false;
                    break;
                }
                const int cellIdx = charToCell.at(pos);
                if(cellIdx < 0) {
                    if(text.at(pos) != QLatin1Char(' ')) {
                        ok = false;
                        break;
                    }
                }else{
                    hasAnyCell = true;
                }
            }
            if(!ok || !hasAnyCell) {
                continue;
            }

            for(int pos = start; pos < start + len; ++pos) {
                claimed[pos] = true;
                const int cellIdx = charToCell.at(pos);
                if(cellIdx >= 0 && cellIdx < line.cs.size()) {
                    TermChar &tc = line.cs[cellIdx];
                    tc.attr.fg.type = TermColor::CT_Truecolor;
                    tc.attr.fg.color = rgb;
                    if(rule.bold) {
                        tc.attr.flags |= TermAttributes::AF_Bold;
                    }
                }
            }
        }
    }
}

void QKxOutputHighlighter::highlightImage(QList<TermLine> &image, bool darkBackground) const
{
    for(int i = 0; i < image.size(); ++i) {
        highlightLine(image[i], darkBackground);
    }
}
