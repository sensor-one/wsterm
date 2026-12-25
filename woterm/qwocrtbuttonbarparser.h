/*******************************************************************************************
*
* Open-source SecureCRT ButtonBarV4/V5 (.ini) importer for FOSTerm (derived from WoTerm).
* Licensed under the Apache License, Version 2.0.
*
*******************************************************************************************/

#pragma once

#include <QByteArray>
#include <QFile>
#include <QHash>
#include <QList>
#include <QRegularExpression>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTextCodec>

struct CrtParsedButton
{
    QString group;
    QString label;
    QString command;
    QString color;
    bool appendEnter;
    bool parseEscapes;
    bool crtEscapes;

    CrtParsedButton()
        : appendEnter(true)
        , parseEscapes(true)
        , crtEscapes(true) {}
};

struct CrtButtonBarParseResult
{
    bool ok = false;
    QString errorMessage;
    QList<CrtParsedButton> buttons;
    QStringList groups;
    int skippedNonSend = 0;
    int skippedEmpty = 0;
};

namespace CrtButtonBarParser {

inline QString decodeIniBytes(const QByteArray &raw)
{
    if(raw.isEmpty()) {
        return QString();
    }
    // Check UTF-8 BOM
    if(raw.size() >= 3
       && static_cast<unsigned char>(raw.at(0)) == 0xEF
       && static_cast<unsigned char>(raw.at(1)) == 0xBB
       && static_cast<unsigned char>(raw.at(2)) == 0xBF) {
        return QString::fromUtf8(raw.constData() + 3, raw.size() - 3);
    }
    // Check UTF-16 LE / BE BOM
    if(raw.size() >= 2) {
        const unsigned char b0 = static_cast<unsigned char>(raw.at(0));
        const unsigned char b1 = static_cast<unsigned char>(raw.at(1));
        if((b0 == 0xFF && b1 == 0xFE) || (b0 == 0xFE && b1 == 0xFF)) {
            QTextCodec *utf16 = QTextCodec::codecForName((b0 == 0xFF) ? "UTF-16LE" : "UTF-16BE");
            if(utf16) {
                return utf16->toUnicode(raw.constData() + 2, raw.size() - 2);
            }
        }
    }
    // Try strict UTF-8 without BOM
    if(QTextCodec *utf8 = QTextCodec::codecForName("UTF-8")) {
        QTextCodec::ConverterState state;
        QString text = utf8->toUnicode(raw.constData(), raw.size(), &state);
        if(state.invalidChars == 0 && state.remainingChars == 0) {
            return text;
        }
    }
    // Fallback to GB18030 / system locale for legacy Windows Chinese CRT INI files
    if(QTextCodec *gb = QTextCodec::codecForName("GB18030")) {
        return gb->toUnicode(raw);
    }
    if(QTextCodec *loc = QTextCodec::codecForLocale()) {
        return loc->toUnicode(raw);
    }
    return QString::fromUtf8(raw);
}

inline QString unescapeCrtGroupName(const QString &raw)
{
    QString out;
    out.reserve(raw.size());
    for(int i = 0; i < raw.size(); ++i) {
        if(raw.at(i) == QLatin1Char('\\') && i + 1 < raw.size()) {
            QChar next = raw.at(i + 1);
            if(next == QLatin1Char('"') || next == QLatin1Char('\\')) {
                out.append(next);
                ++i;
                continue;
            }
        }
        out.append(raw.at(i));
    }
    return out.trimmed();
}

// Splits a SecureCRT ButtonBarV4/V5 INI CSV line where:
//   - \, is an escaped literal comma
//   - \\ is an escaped literal backslash (SecureCRT writes GUI \r, \n, \p, \\ as \\r, \\n, \\p, \\\\)
//   - Single \x (for hand-edited INI files containing \r, \n, \p, \003) is preserved intact.
inline QStringList splitButtonFields(const QString &line)
{
    QStringList fields;
    QString cur;
    cur.reserve(line.size());
    for(int i = 0; i < line.size(); ++i) {
        QChar ch = line.at(i);
        if(ch == QLatin1Char('\\') && i + 1 < line.size()) {
            QChar next = line.at(i + 1);
            if(next == QLatin1Char(',')) {
                cur.append(QLatin1Char(','));
                ++i;
                continue;
            }
            if(next == QLatin1Char('\\')) {
                cur.append(QLatin1Char('\\'));
                ++i;
                continue;
            }
            cur.append(ch);
            cur.append(next);
            ++i;
            continue;
        }
        if(ch == QLatin1Char(',')) {
            fields.append(cur);
            cur.clear();
            continue;
        }
        cur.append(ch);
    }
    fields.append(cur);
    return fields;
}

inline QString unescapeCrtLabel(const QString &raw)
{
    // splitButtonFields() already unescaped the INI CSV layer (\, -> , and \\ -> \).
    return raw.trimmed();
}

inline QString parseCrtColorHex(const QString &rawField)
{
    QString s = rawField.trimmed();
    if(s.startsWith(QLatin1Char('#'))) {
        s.remove(0, 1);
    }
    static const QRegularExpression hexRx(QStringLiteral("^[0-9a-fA-F]{6}([0-9a-fA-F]{2})?$"));
    if(!hexRx.match(s).hasMatch()) {
        return QString();
    }
    QString lower = s.toLower();
    if(lower == QStringLiteral("000000")
       || lower == QStringLiteral("00000000")
       || lower == QStringLiteral("ffffff")
       || lower == QStringLiteral("ffffffff")
       || lower == QStringLiteral("00ffffff")) {
        return QString();
    }
    // 8-digit 00RRGGBB -> take trailing 6 hex digits
    QString rgb = (lower.size() == 8) ? lower.right(6) : lower;
    if(rgb == QStringLiteral("000000") || rgb == QStringLiteral("ffffff")) {
        return QString();
    }
    return QStringLiteral("#") + rgb;
}

// Converts SecureCRT SEND command string into FOSTerm quick command format:
//   - Trailing \r / \r\n / \n sets appendEnter=true and strips the final newline
//   - Internal \r / \r\n / \n becomes multiline '\n'
//   - \p (1s pause, consecutive \p\p -> 2s) at line boundary becomes "@delay <sec>" lines;
//     mid-line \p without a preceding \r/\n stays inline as "\p" so no spurious Enter is injected
//   - \e -> \x1b, \b -> \x08, octal \nnn -> \xHH (or \r/\n/\t/\x08)
//   - \\ remains \\ (with parseEscapes=true)
inline void convertCrtSendCommand(const QString &rawCmd, QString *outCommand, bool *outAppendEnter)
{
    enum TokType { TokText, TokNewline, TokPause };
    struct Token {
        TokType type;
        QString text;

        Token(TokType t = TokText, const QString &s = QString())
            : type(t), text(s) {}
    };

    QList<Token> tokens;
    auto pushText = [&](const QString &s) {
        if(s.isEmpty()) {
            return;
        }
        if(!tokens.isEmpty() && tokens.last().type == TokText) {
            tokens.last().text.append(s);
        }else{
            tokens.append(Token(TokText, s));
        }
    };

    const int n = rawCmd.size();
    for(int i = 0; i < n; ++i) {
        QChar ch = rawCmd.at(i);
        if(ch == QLatin1Char('\\') && i + 1 < n) {
            QChar next = rawCmd.at(i + 1);
            if(next == QLatin1Char('\\')) {
                pushText(QStringLiteral("\\\\"));
                ++i;
                continue;
            }
            if(next == QLatin1Char('r')) {
                // Consume \r\n pair as a single newline
                if(i + 3 < n && rawCmd.at(i + 2) == QLatin1Char('\\') && rawCmd.at(i + 3) == QLatin1Char('n')) {
                    i += 3;
                }else{
                    ++i;
                }
                tokens.append(Token(TokNewline, QString()));
                continue;
            }
            if(next == QLatin1Char('n')) {
                tokens.append(Token(TokNewline, QString()));
                ++i;
                continue;
            }
            if(next == QLatin1Char('p')) {
                tokens.append(Token(TokPause, QString()));
                ++i;
                continue;
            }
            if(next == QLatin1Char('t')) {
                pushText(QStringLiteral("\\t"));
                ++i;
                continue;
            }
            if(next == QLatin1Char('e')) {
                pushText(QStringLiteral("\\x1b"));
                ++i;
                continue;
            }
            if(next == QLatin1Char('b')) {
                pushText(QStringLiteral("\\x08"));
                ++i;
                continue;
            }
            // Octal escape \nnn (1 to 3 octal digits, standard SecureCRT notation e.g. \003, \033)
            if(next >= QLatin1Char('0') && next <= QLatin1Char('7')) {
                int len = 1;
                if(i + 2 < n && rawCmd.at(i + 2) >= QLatin1Char('0') && rawCmd.at(i + 2) <= QLatin1Char('7')) {
                    len = 2;
                    if(i + 3 < n && rawCmd.at(i + 3) >= QLatin1Char('0') && rawCmd.at(i + 3) <= QLatin1Char('7')) {
                        len = 3;
                    }
                }
                bool ok = false;
                int val = rawCmd.mid(i + 1, len).toInt(&ok, 8);
                if(ok && val >= 0 && val <= 255) {
                    if(val == 13 || val == 10) {
                        tokens.append(Token(TokNewline, QString()));
                    }else if(val == 9) {
                        pushText(QStringLiteral("\\t"));
                    }else{
                        pushText(QStringLiteral("\\x%1").arg(val, 2, 16, QLatin1Char('0')));
                    }
                    i += len;
                    continue;
                }
            }
            // Any other escape: preserve literal character (e.g. \v or unknown)
            pushText(QString(ch) + next);
            ++i;
            continue;
        }
        pushText(QString(ch));
    }

    bool appendEnter = false;
    bool trailingEnterAfterPause = false;
    int trailingConsecutiveEnters = 0;
    if(!tokens.isEmpty() && tokens.last().type == TokNewline) {
        int idx = tokens.size() - 1;
        while(idx >= 0 && tokens.at(idx).type == TokNewline) {
            ++trailingConsecutiveEnters;
            --idx;
        }
        if(trailingConsecutiveEnters >= 2) {
            // Multiple trailing Enters (e.g. cmd\r\r or \r\r): emit explicit \r escapes so exact CR count is preserved.
            while(!tokens.isEmpty() && tokens.last().type == TokNewline) {
                tokens.removeLast();
            }
            appendEnter = false;
        }else{
            tokens.removeLast();
            if(!tokens.isEmpty() && tokens.last().type == TokPause) {
                // e.g. cmd\r\p\r: emit explicit \r after @delay so buildCommandSteps sends CR after pause.
                trailingEnterAfterPause = true;
                appendEnter = false;
            }else{
                appendEnter = true;
            }
        }
    }

    QStringList lines;
    QString currentLine;
    bool hasCurrentLine = false;
    int pendingPauseSec = 0;

    auto flushPendingPause = [&]() {
        if(pendingPauseSec > 0) {
            lines.append(QStringLiteral("@delay %1").arg(pendingPauseSec));
            pendingPauseSec = 0;
        }
    };

    for(const Token &tok : tokens) {
        if(tok.type == TokPause) {
            if(hasCurrentLine) {
                // Mid-line pause without preceding newline (e.g. y\pconfirm): keep inline \p so no extra Enter is sent.
                currentLine.append(QStringLiteral("\\p"));
            }else{
                pendingPauseSec += 1;
            }
        }else if(tok.type == TokNewline) {
            if(pendingPauseSec > 0) {
                flushPendingPause();
                lines.append(QStringLiteral("\\r"));
            }else{
                lines.append(currentLine);
                currentLine.clear();
                hasCurrentLine = false;
            }
        }else{
            flushPendingPause();
            currentLine.append(tok.text);
            hasCurrentLine = true;
        }
    }
    if(hasCurrentLine) {
        if(trailingConsecutiveEnters >= 2) {
            for(int k = 0; k < trailingConsecutiveEnters; ++k) {
                currentLine.append(QStringLiteral("\\r"));
            }
        }
        lines.append(currentLine);
    }else if(trailingConsecutiveEnters >= 2) {
        flushPendingPause();
        QString enters;
        for(int k = 0; k < trailingConsecutiveEnters; ++k) {
            enters.append(QStringLiteral("\\r"));
        }
        lines.append(enters);
    }
    if(pendingPauseSec > 0) {
        if(!lines.isEmpty() && !trailingEnterAfterPause && !appendEnter) {
            // Command ended with \r\p (newline before trailing pause, no final Enter): make the CR before @delay explicit.
            if(!lines.last().endsWith(QStringLiteral("\\r"))) {
                lines.last().append(QStringLiteral("\\r"));
            }
        }
        lines.append(QStringLiteral("@delay %1").arg(pendingPauseSec));
    }
    if(trailingEnterAfterPause) {
        if(hasCurrentLine) {
            // Inline pause at end of currentLine (e.g. y\p\r, y\p\p\r):
            // set appendEnter=true so buildCommandSteps emits exactly ONE CR after the inline \p delay.
            appendEnter = true;
        }else{
            lines.append(QStringLiteral("\\r"));
        }
    }

    if(outCommand) {
        *outCommand = lines.join(QLatin1Char('\n'));
    }
    if(outAppendEnter) {
        *outAppendEnter = appendEnter;
    }
}

inline CrtButtonBarParseResult parseText(const QString &content)
{
    CrtButtonBarParseResult res;
    res.ok = true;

    QString normalized = content;
    normalized.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    normalized.replace(QLatin1Char('\r'), QLatin1Char('\n'));

    static const QRegularExpression barHeaderRx(
        QStringLiteral("^Z:\"((?:[^\"\\\\]|\\\\.)*)\"\\s*=\\s*[0-9a-fA-F]+\\s*$"));
    static const QRegularExpression topLevelKeyRx(
        QStringLiteral("^[A-Za-z]:\".*\"\\s*="));

    QString currentGroup;
    bool inButtonBar = false;
    QSet<QString> seenGroups;

    const QStringList rawLines = normalized.split(QLatin1Char('\n'));
    for(const QString &rawLine : rawLines) {
        if(rawLine.trimmed().isEmpty()) {
            continue;
        }
        const bool isIndented = rawLine.startsWith(QLatin1Char(' ')) || rawLine.startsWith(QLatin1Char('\t'));
        if(!isIndented) {
            QRegularExpressionMatch hm = barHeaderRx.match(rawLine.trimmed());
            if(hm.hasMatch()) {
                currentGroup = unescapeCrtGroupName(hm.captured(1));
                if(currentGroup.isEmpty()) {
                    currentGroup = QStringLiteral("Default");
                }
                inButtonBar = true;
                continue;
            }
            if(topLevelKeyRx.match(rawLine.trimmed()).hasMatch()) {
                inButtonBar = false;
                continue;
            }
            // Fallback: allow unindented SEND,... lines if a user pasted raw button rows
            const QString trimmed = rawLine.trimmed();
            if(!trimmed.startsWith(QStringLiteral("SEND,"), Qt::CaseInsensitive)
               && !trimmed.startsWith(QStringLiteral("SEND_STRING,"), Qt::CaseInsensitive)) {
                continue;
            }
            if(currentGroup.isEmpty()) {
                currentGroup = QStringLiteral("Default");
            }
        }else if(!inButtonBar) {
            continue;
        }

        const QString entryLine = rawLine.trimmed();
        if(entryLine.isEmpty()) {
            continue;
        }

        const QStringList fields = splitButtonFields(entryLine);
        if(fields.isEmpty()) {
            res.skippedEmpty++;
            continue;
        }

        const QString action = fields.at(0).trimmed();
        if(action.isEmpty()) {
            res.skippedEmpty++;
            continue;
        }
        if(action.compare(QStringLiteral("SEND"), Qt::CaseInsensitive) != 0
           && action.compare(QStringLiteral("SEND_STRING"), Qt::CaseInsensitive) != 0) {
            res.skippedNonSend++;
            continue;
        }

        const QString rawCmd = (fields.size() > 1) ? fields.at(1) : QString();
        const QString rawLabel = (fields.size() > 2) ? fields.at(2) : QString();
        if(rawCmd.isEmpty() && rawLabel.trimmed().isEmpty()) {
            res.skippedEmpty++;
            continue;
        }

        QString convertedCmd;
        bool appendEnter = false;
        convertCrtSendCommand(rawCmd, &convertedCmd, &appendEnter);

        QString label = unescapeCrtLabel(rawLabel);
        if(label.isEmpty()) {
            QString firstLine = convertedCmd.section(QLatin1Char('\n'), 0, 0).trimmed();
            label = firstLine.left(20);
        }
        if(label.isEmpty() && convertedCmd.isEmpty()) {
            res.skippedEmpty++;
            continue;
        }

        QString color;
        if(fields.size() > 3) {
            color = parseCrtColorHex(fields.at(3));
        }

        const QString groupName = currentGroup.isEmpty() ? QStringLiteral("Default") : currentGroup;
        if(!seenGroups.contains(groupName)) {
            seenGroups.insert(groupName);
            res.groups.append(groupName);
        }

        CrtParsedButton btn;
        btn.group = groupName;
        btn.label = label;
        btn.command = convertedCmd;
        btn.color = color;
        btn.appendEnter = appendEnter;
        btn.parseEscapes = true;
        res.buttons.append(btn);
    }

    return res;
}

inline CrtButtonBarParseResult parseFile(const QString &filePath)
{
    CrtButtonBarParseResult res;
    QFile f(filePath);
    if(!f.open(QIODevice::ReadOnly)) {
        res.ok = false;
        res.errorMessage = f.errorString();
        return res;
    }
    const QByteArray raw = f.readAll();
    f.close();
    return parseText(decodeIniBytes(raw));
}

struct ParsedCommandStep
{
    int delayMs;
    QByteArray payload;

    ParsedCommandStep(int ms = 0, const QByteArray &data = QByteArray())
        : delayMs(ms), payload(data) {}
};

namespace Detail {

inline int parseDelayTokenMs(const QString &numStr, const QString &unitStr)
{
    bool ok = false;
    double val = numStr.toDouble(&ok);
    if(!ok || val <= 0.0) {
        return 0;
    }
    if(unitStr.compare(QStringLiteral("ms"), Qt::CaseInsensitive) == 0) {
        return qMax(0, qRound(val));
    }
    return qMax(0, qRound(val * 1000.0));
}

inline bool matchStandaloneDelayLine(const QString &line, int *outMs)
{
    // Matches: @delay 2, @delay 1.5s, @delay 500ms, @sleep 3, @wait(2.5)
    static const QRegularExpression rx(
        QStringLiteral("^\\s*@(?:delay|sleep|wait)\\s*(?:\\(\\s*(\\d+(?:\\.\\d+)?)\\s*(ms|s)?\\s*\\)|(\\d+(?:\\.\\d+)?)\\s*(ms|s)?)\\s*$"),
        QRegularExpression::CaseInsensitiveOption);
    QRegularExpressionMatch m = rx.match(line);
    if(!m.hasMatch()) {
        return false;
    }
    QString num = !m.captured(1).isEmpty() ? m.captured(1) : m.captured(3);
    QString unit = !m.captured(1).isEmpty() ? m.captured(2) : m.captured(4);
    if(outMs) {
        *outMs = parseDelayTokenMs(num, unit);
    }
    return true;
}

inline bool matchInlineDelayPrefix(const QString &line, int *outMs, QString *outRemainder)
{
    // Matches: @delay(2) cmd, @delay(1.5s) cmd, @sleep(500ms) cmd
    static const QRegularExpression rx(
        QStringLiteral("^\\s*@(?:delay|sleep|wait)\\s*\\(\\s*(\\d+(?:\\.\\d+)?)\\s*(ms|s)?\\s*\\)\\s*(.*)$"),
        QRegularExpression::CaseInsensitiveOption);
    QRegularExpressionMatch m = rx.match(line);
    if(!m.hasMatch()) {
        return false;
    }
    if(outMs) {
        *outMs = parseDelayTokenMs(m.captured(1), m.captured(2));
    }
    if(outRemainder) {
        *outRemainder = m.captured(3);
    }
    return true;
}

struct EscapedLineSegments
{
    QList<ParsedCommandStep> segments;
    int trailingDelayMs;

    EscapedLineSegments() : trailingDelayMs(0) {}
};

inline EscapedLineSegments parseLineSegments(const QString &line, bool parseEscapes, bool crtEscapes)
{
    EscapedLineSegments res;
    if(!parseEscapes) {
        QByteArray bytes = line.toUtf8();
        if(!bytes.isEmpty()) {
            res.segments.append(ParsedCommandStep(0, bytes));
        }
        return res;
    }

    const QByteArray utf8 = line.toUtf8();
    const int n = utf8.size();
    QByteArray cur;
    cur.reserve(n);
    int pendingDelayMs = 0;

    for(int i = 0; i < n; ++i) {
        char c = utf8.at(i);
        if(c == '\\' && i + 1 < n) {
            char next = utf8.at(i + 1);
            if(next == '\\') {
                cur.append('\\');
                ++i;
                continue;
            }
            if(crtEscapes && next == 'p') {
                if(!cur.isEmpty()) {
                    res.segments.append(ParsedCommandStep(pendingDelayMs, cur));
                    cur.clear();
                    pendingDelayMs = 0;
                }
                pendingDelayMs += 1000;
                ++i;
                continue;
            }
            if(next == 'r') {
                if(i + 3 < n && utf8.at(i + 2) == '\\' && utf8.at(i + 3) == 'n') {
                    i += 3;
                }else{
                    ++i;
                }
                cur.append('\r');
                continue;
            }
            if(next == 'n') {
                cur.append('\r');
                ++i;
                continue;
            }
            if(next == 't') {
                cur.append('\t');
                ++i;
                continue;
            }
            if(next == 'e') {
                cur.append('\x1b');
                ++i;
                continue;
            }
            if(crtEscapes && next == 'b') {
                cur.append('\x08');
                ++i;
                continue;
            }
            if(next == 'x' && i + 3 < n) {
                const unsigned char h1 = static_cast<unsigned char>(utf8.at(i + 2));
                const unsigned char h2 = static_cast<unsigned char>(utf8.at(i + 3));
                const bool h1Hex = (h1 >= '0' && h1 <= '9') || (h1 >= 'a' && h1 <= 'f') || (h1 >= 'A' && h1 <= 'F');
                const bool h2Hex = (h2 >= '0' && h2 <= '9') || (h2 >= 'a' && h2 <= 'f') || (h2 >= 'A' && h2 <= 'F');
                if(h1Hex && h2Hex) {
                    bool ok = false;
                    int val = QByteArray(utf8.constData() + i + 2, 2).toInt(&ok, 16);
                    if(ok) {
                        cur.append(static_cast<char>(val & 0xFF));
                        i += 3;
                        continue;
                    }
                }
            }
            if(crtEscapes && next >= '0' && next <= '7') {
                int len = 1;
                if(i + 2 < n && utf8.at(i + 2) >= '0' && utf8.at(i + 2) <= '7') {
                    len = 2;
                    if(i + 3 < n && utf8.at(i + 3) >= '0' && utf8.at(i + 3) <= '7') {
                        len = 3;
                    }
                }
                bool ok = false;
                int val = QByteArray(utf8.constData() + i + 1, len).toInt(&ok, 8);
                if(ok && val >= 0 && val <= 255) {
                    cur.append(static_cast<char>(val & 0xFF));
                    i += len;
                    continue;
                }
            }
        }
        cur.append(c);
    }

    if(!cur.isEmpty()) {
        res.segments.append(ParsedCommandStep(pendingDelayMs, cur));
        pendingDelayMs = 0;
    }
    res.trailingDelayMs = pendingDelayMs;
    return res;
}

} // namespace Detail

inline QList<ParsedCommandStep> buildCommandSteps(const QString &command,
                                                  bool appendEnter,
                                                  bool parseEscapes,
                                                  bool crtEscapes = false)
{
    QList<ParsedCommandStep> steps;
    QString normalized = command;
    normalized.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    normalized.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    const QStringList lines = normalized.split(QLatin1Char('\n'));

    // Collect actual command lines separately from @delay directives so trailing @delay lines
    // never cause an earlier command line to send an unwanted Enter when appendEnter is false.
    struct PendingCmdLine
    {
        int delayMs;
        QString text;

        PendingCmdLine(int ms = 0, const QString &t = QString())
            : delayMs(ms), text(t) {}
    };
    QList<PendingCmdLine> cmdLines;
    int pendingDelayMs = 0;
    for(int i = 0; i < lines.size(); ++i) {
        const QString &rawLine = lines.at(i);
        int ms = 0;
        if(Detail::matchStandaloneDelayLine(rawLine, &ms)) {
            pendingDelayMs += ms;
            continue;
        }
        QString rem;
        if(Detail::matchInlineDelayPrefix(rawLine, &ms, &rem)) {
            pendingDelayMs += ms;
            cmdLines.append(PendingCmdLine(pendingDelayMs, rem));
            pendingDelayMs = 0;
            continue;
        }
        cmdLines.append(PendingCmdLine(pendingDelayMs, rawLine));
        pendingDelayMs = 0;
    }

    // Preserve legacy behavior: when command ends with a trailing newline ("pwd\n") and appendEnter is on,
    // do not append a second redundant Enter.
    if(appendEnter && cmdLines.size() > 1
       && cmdLines.last().text.isEmpty() && cmdLines.last().delayMs == 0) {
        cmdLines.removeLast();
    }

    auto appendStep = [&](int delayMs, const QByteArray &payload) {
        if(payload.isEmpty()) {
            return;
        }
        if(delayMs == 0 && !steps.isEmpty()) {
            steps.last().payload.append(payload);
        }else{
            steps.append(ParsedCommandStep(delayMs, payload));
        }
    };

    int carryDelayMs = 0;
    for(int i = 0; i < cmdLines.size(); ++i) {
        const PendingCmdLine &pl = cmdLines.at(i);
        const bool isLast = (i == cmdLines.size() - 1);
        const bool needCr = !isLast || appendEnter;
        carryDelayMs += pl.delayMs;

        const Detail::EscapedLineSegments parsed = Detail::parseLineSegments(pl.text, parseEscapes, crtEscapes);
        if(parsed.segments.isEmpty()) {
            carryDelayMs += parsed.trailingDelayMs;
            if(needCr) {
                appendStep(carryDelayMs, QByteArray("\r"));
                carryDelayMs = 0;
            }
            continue;
        }

        for(int s = 0; s < parsed.segments.size(); ++s) {
            const ParsedCommandStep &seg = parsed.segments.at(s);
            const bool isLastSeg = (s == parsed.segments.size() - 1);
            int d = (s == 0) ? (carryDelayMs + seg.delayMs) : seg.delayMs;
            if(s == 0) {
                carryDelayMs = 0;
            }
            QByteArray payload = seg.payload;
            if(isLastSeg && parsed.trailingDelayMs == 0 && needCr && !payload.endsWith('\r')) {
                payload.append('\r');
            }
            appendStep(d, payload);
        }

        if(parsed.trailingDelayMs > 0) {
            carryDelayMs += parsed.trailingDelayMs;
            if(needCr) {
                appendStep(carryDelayMs, QByteArray("\r"));
                carryDelayMs = 0;
            }
        }
    }

    return steps;
}

} // namespace CrtButtonBarParser
