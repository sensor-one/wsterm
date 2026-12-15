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
    bool appendEnter = true;
    bool parseEscapes = true;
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

// Splits a SecureCRT button CSV line where \, is an escaped literal comma
// and \\ is an escaped backslash (so \\, ends the field with a trailing \\).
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
                cur.append(QStringLiteral("\\\\"));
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
    QString out;
    out.reserve(raw.size());
    for(int i = 0; i < raw.size(); ++i) {
        if(raw.at(i) == QLatin1Char('\\') && i + 1 < raw.size()) {
            QChar next = raw.at(i + 1);
            if(next == QLatin1Char('\\') || next == QLatin1Char(',')) {
                out.append(next);
                ++i;
                continue;
            }
        }
        out.append(raw.at(i));
    }
    return out.trimmed();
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
//   - \p (1s pause, consecutive \p\p -> 2s) becomes "@delay <sec>" lines
//   - \e -> \x1b, octal \nnn -> \xHH (or \r/\n/\t)
//   - \\ remains \\ (with parseEscapes=true)
inline void convertCrtSendCommand(const QString &rawCmd, QString *outCommand, bool *outAppendEnter)
{
    enum TokType { TokText, TokNewline, TokPause };
    struct Token {
        TokType type;
        QString text;
    };

    QList<Token> tokens;
    auto pushText = [&](const QString &s) {
        if(s.isEmpty()) {
            return;
        }
        if(!tokens.isEmpty() && tokens.last().type == TokText) {
            tokens.last().text.append(s);
        }else{
            tokens.append(Token{TokText, s});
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
                tokens.append(Token{TokNewline, QString()});
                continue;
            }
            if(next == QLatin1Char('n')) {
                tokens.append(Token{TokNewline, QString()});
                ++i;
                continue;
            }
            if(next == QLatin1Char('p')) {
                tokens.append(Token{TokPause, QString()});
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
                    if(val == 13) {
                        tokens.append(Token{TokNewline, QString()});
                    }else if(val == 10) {
                        tokens.append(Token{TokNewline, QString()});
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
    if(!tokens.isEmpty() && tokens.last().type == TokNewline) {
        appendEnter = true;
        tokens.removeLast();
    }

    QStringList lines;
    QString currentLine;
    bool hasCurrentLine = false;
    int pendingPauseSec = 0;

    auto flushPendingPause = [&]() {
        if(pendingPauseSec > 0) {
            if(hasCurrentLine) {
                lines.append(currentLine);
                currentLine.clear();
                hasCurrentLine = false;
            }
            lines.append(QStringLiteral("@delay %1").arg(pendingPauseSec));
            pendingPauseSec = 0;
        }
    };

    for(const Token &tok : tokens) {
        if(tok.type == TokPause) {
            if(hasCurrentLine) {
                lines.append(currentLine);
                currentLine.clear();
                hasCurrentLine = false;
            }
            pendingPauseSec += 1;
        }else if(tok.type == TokNewline) {
            if(pendingPauseSec > 0) {
                flushPendingPause();
                // The newline itself is an empty line after pause
                lines.append(QString());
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
        lines.append(currentLine);
    }
    if(pendingPauseSec > 0) {
        lines.append(QStringLiteral("@delay %1").arg(pendingPauseSec));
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

} // namespace CrtButtonBarParser
