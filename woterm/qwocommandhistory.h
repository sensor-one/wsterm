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

#pragma once

#include "qwosshpathresolver.h"

#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QList>
#include <QHash>
#include <QRegularExpression>
#include <algorithm>
#include <cmath>

class QTimer;

struct WoCommandHistoryEntry {
    QString command;
    int count = 0;
    qint64 lastUsed = 0;
    QStringList sessions;
};

struct WoCommandSuggestion {
    QString command;
    int count = 0;
    bool fromCurrentSession = false;
};

namespace WoCommandHistoryUtil {

inline bool isPasswordPromptLine(const QString &line)
{
    const QString low = line.toLower();
    if(low.contains(QStringLiteral("password:"))
       || low.contains(QStringLiteral("password for "))
       || low.contains(QStringLiteral("passphrase"))
       || low.contains(QStringLiteral("enter pin"))
       || low.contains(QStringLiteral("passcode"))
       || low.contains(QStringLiteral("verification code"))
       || low.contains(QStringLiteral("otp:"))) {
        return true;
    }
    return false;
}

// Extracts the command text typed after the shell prompt delimiter on the current cursor line.
// Preserves trailing spaces (e.g. "docker ") so prefix auto-completion works as the user types.
// Sets *outHasLeadingSpace = true if the user typed an explicit leading space (ignorespace).
// Sets *outHasPrompt = true if a recognized shell prompt delimiter was found (even when typed text is empty).
inline QString extractTypedCommand(const QString &lineBeforeCursor,
                                   bool *outHasLeadingSpace = nullptr,
                                   bool *outHasPrompt = nullptr)
{
    if(outHasLeadingSpace) {
        *outHasLeadingSpace = false;
    }
    if(outHasPrompt) {
        *outHasPrompt = false;
    }
    if(lineBeforeCursor.isEmpty() || isPasswordPromptLine(lineBeforeCursor)) {
        return QString();
    }

    // Strip leading whitespace only (keep trailing spaces intact!)
    int lead = 0;
    while(lead < lineBeforeCursor.size() && lineBeforeCursor.at(lead).isSpace()) {
        ++lead;
    }
    const QString ltrimmed = (lead > 0) ? lineBeforeCursor.mid(lead) : lineBeforeCursor;
    if(ltrimmed.isEmpty()) {
        return QString();
    }

    int delimIdx = -1;

    // 1. Prefer complete, anchored shell prompts FIRST so shell redirections like
    //    "echo ok > notes.txt" inside a command are never mistaken for a prompt delimiter.
    //    Classic user@host:/path$ , [user@host dir]# , PS C:\Users\foo> , C:\Users\foo>
    static const QRegularExpression rxColonPrompt(
        QStringLiteral("^(?:\\([^)]*\\)\\s*)?[A-Za-z0-9._-]+@[A-Za-z0-9._-]+\\s*:[^$#%>\\x{276F}\\x{279C}]*?\\s*(?:\\([^)]*\\)\\s*)?([$#%>\\x{276F}\\x{279C}])(?:\\s|$)"));
    QRegularExpressionMatch mColon = rxColonPrompt.match(ltrimmed);
    if(mColon.hasMatch()) {
        delimIdx = mColon.capturedStart(1);
    }
    if(delimIdx <= 0) {
        static const QRegularExpression rxBracketPrompt(
            QStringLiteral("^(?:\\([^)]*\\)\\s*)?\\[[^\\]]+\\]\\s*([$#%>\\x{276F}\\x{279C}])(?:\\s|$)"));
        QRegularExpressionMatch mBr = rxBracketPrompt.match(ltrimmed);
        if(mBr.hasMatch()) {
            delimIdx = mBr.capturedStart(1);
        }
    }
    if(delimIdx <= 0) {
        static const QRegularExpression rxWinPrompt(
            QStringLiteral("^(?:\\([^)]*\\)\\s*)?(?:PS\\s+)?[A-Za-z]:\\\\[^>]*?(>)(?:\\s|$)"));
        QRegularExpressionMatch mWin = rxWinPrompt.match(ltrimmed);
        if(mWin.hasMatch()) {
            delimIdx = mWin.capturedStart(1);
        }
    }
    if(delimIdx <= 0) {
        static const QRegularExpression rxBarePathPrompt(
            QStringLiteral("^(?:\\([^)]*\\)\\s*)?(?:\\\\?~(?:/[^\\s$#%>]*)?|/[^\\s$#%>]*)\\s+([$#%>\\x{276F}\\x{279C}])(?:\\s|$)"));
        QRegularExpressionMatch mBare = rxBarePathPrompt.match(ltrimmed);
        if(mBare.hasMatch()) {
            delimIdx = mBare.capturedStart(1);
        }
    }
    if(delimIdx <= 0) {
        // Modern Powerline/Starship/NerdFont prompts with distinctive Unicode glyph or PUA icons
        delimIdx = SshPathResolver::Detail::findPromptDelimiterIndex(ltrimmed, true);
    }
    if(delimIdx <= 0) {
        // Plain-ASCII Starship timestamp prompt (e.g. "skdong ~/work 11:04 > cmd")
        static const QRegularExpression rxTimePrompt(
            QStringLiteral("^.+?\\b\\d{1,2}:\\d{2}(?::\\d{2})?\\s*([$#%>])(?:\\s|$)"));
        QRegularExpressionMatch mTime = rxTimePrompt.match(ltrimmed);
        if(mTime.hasMatch()) {
            delimIdx = mTime.capturedStart(1);
        }
    }
    if(delimIdx <= 0) {
        // Simple shell prompts without user@host (e.g. "bash-5.1$ ", "sh-4.4# ", "zsh% ", "Router# ")
        // Deliberately excludes space-separated '>' so redirections are never misread as prompts.
        static const QRegularExpression rxSimplePrompt(
            QStringLiteral("^(?:\\([^)]*\\)\\s*)?[A-Za-z0-9._~:/()-]+([$#%])(?:\\s|$)"));
        QRegularExpressionMatch mSimple = rxSimplePrompt.match(ltrimmed);
        if(mSimple.hasMatch()) {
            delimIdx = mSimple.capturedStart(1);
        }
    }
    if(delimIdx <= 0) {
        return QString();
    }
    if(outHasPrompt) {
        *outHasPrompt = true;
    }
    if(delimIdx + 1 >= ltrimmed.size()) {
        return QString();
    }

    QString after = ltrimmed.mid(delimIdx + 1);
    if(after.startsWith(QLatin1Char(' '))) {
        // Consume the single conventional space after the prompt symbol ("$ ")
        after.remove(0, 1);
    }
    if(!after.isEmpty() && after.at(0).isSpace()) {
        if(outHasLeadingSpace) {
            *outHasLeadingSpace = true;
        }
    }
    return after;
}

inline bool isSensitiveOrIgnoredCommand(const QString &rawCmd)
{
    const QString cmd = rawCmd.trimmed();
    if(cmd.size() < 2 || cmd.size() > 512) {
        return true;
    }
    for(int i = 0; i < cmd.size(); ++i) {
        if(cmd.at(i).unicode() < 0x20) {
            return true;
        }
    }

    const QString upper = cmd.toUpper();
    if(upper.contains(QStringLiteral("PASSWORD="))
       || upper.contains(QStringLiteral("PASSWD="))
       || upper.contains(QStringLiteral("SECRET="))
       || upper.contains(QStringLiteral("SECRET_KEY="))
       || upper.contains(QStringLiteral("API_KEY="))
       || upper.contains(QStringLiteral("ACCESS_KEY="))
       || upper.contains(QStringLiteral("AUTH_TOKEN="))
       || upper.contains(QStringLiteral("BEARER "))
       || upper.contains(QStringLiteral("PRIVATE_KEY"))) {
        return true;
    }

    // Filter environment/variable/flag assignments containing credential/secret keywords
    // (e.g. "export TOKEN=demo-value", "GITHUB_TOKEN=...", "$env:API_TOKEN=...", "--token=...")
    static const QRegularExpression rxSensitiveAssign(
        QStringLiteral("(?:^|[\\s;$:])[A-Za-z0-9_.-]*(?:PASS(?:W(?:OR)?D)?|TOKEN|SECRET|API_?KEY|ACCESS_?KEY|PRIVATE_?KEY|AUTH(?:_?HEADER)?|CREDENTIAL|COOKIE|JWT)[A-Za-z0-9_.-]*\\s*=\\s*\\S"),
        QRegularExpression::CaseInsensitiveOption);
    if(rxSensitiveAssign.match(cmd).hasMatch()) {
        return true;
    }

    // Filter HTTP auth headers, CLI secret flags, and URLs with embedded user:pass@host credentials
    static const QRegularExpression rxSensitiveCmd(
        QStringLiteral("(?:^|\\s)(?:sshpass\\s+-p|chpasswd|mysql(?:dump)?\\b.*(?:\\s-p\\S|--password=\\S)|mariadb\\b.*(?:\\s-p\\S|--password=\\S)|curl\\b.*\\s(?:-u|--user)\\s+\\S+:\\S+|redis-cli\\b.*\\s-a\\s+\\S+|docker\\s+login\\b.*\\s-p\\s+\\S+|(?:--password|--passwd|--token|--access-token|--auth-token|--api-key|--secret|--client-secret)\\s+\\S)|(?:authorization|x-api-key|x-auth-token)\\s*:\\s*\\S|[a-z][a-z0-9+.-]*://[^/\\s:@]+:[^/\\s@]+@"),
        QRegularExpression::CaseInsensitiveOption);
    if(rxSensitiveCmd.match(cmd).hasMatch()) {
        return true;
    }

    return false;
}

// Splits a dispatched text payload (CR, LF, or CRLF delimited) into individual command lines
// suitable for history recording, preserving ignorespace semantics and never merging lines.
inline QStringList extractHistoryLinesFromDispatch(const QString &dispatchedText)
{
    QStringList out;
    if(dispatchedText.isEmpty()) {
        return out;
    }
    QString normalized = dispatchedText;
    normalized.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    normalized.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    const QStringList lines = normalized.split(QLatin1Char('\n'));
    for(int i = 0; i < lines.size(); ++i) {
        const QString &ln = lines.at(i);
        if(ln.isEmpty() || ln.at(0).isSpace()) {
            continue;
        }
        const QString trimmed = ln.trimmed();
        if(!trimmed.isEmpty()) {
            out.append(trimmed);
        }
    }
    return out;
}

// Tracks locally typed keystrokes against asynchronous/chunked terminal echo so autocomplete
// never pops up or accepts a suffix while earlier keystrokes or backspaces are still in flight.
struct AutoCompleteEchoTracker {
    bool awaitingEcho;
    bool expectedValid;
    QString expectedCommand;

    AutoCompleteEchoTracker()
        : awaitingEcho(false)
        , expectedValid(false)
    {
    }

    void reset()
    {
        awaitingEcho = false;
        expectedValid = false;
        expectedCommand.clear();
    }

    QString commandForHistory(const QString &line) const
    {
        // Enter can arrive before the last chunk of remote echo. Never learn a partial command.
        if(awaitingEcho) {
            return QString();
        }
        bool hasLeadingSpace = false;
        const QString cmd = extractTypedCommand(line, &hasLeadingSpace);
        return hasLeadingSpace ? QString() : cmd;
    }

    void onLocalKey(const QString &liveBeforeCursor,
                    const QString &liveAfterCursor,
                    bool gotLine,
                    bool isBackspace,
                    const QString &printableText)
    {
        if(!awaitingEcho) {
            expectedValid = false;
            expectedCommand.clear();
            if(gotLine && liveAfterCursor.trimmed().isEmpty()) {
                bool hasLead = false;
                bool hasPrompt = false;
                const QString extracted = extractTypedCommand(liveBeforeCursor, &hasLead, &hasPrompt);
                if(hasPrompt && !hasLead) {
                    expectedCommand = extracted;
                    expectedValid = true;
                }
            }
        }
        if(expectedValid) {
            if(isBackspace) {
                // Backspace at an empty prompt is a no-op and may produce no echo.
                if(!expectedCommand.isEmpty()) {
                    expectedCommand.chop(1);
                }else if(!awaitingEcho) {
                    return;
                }
            }else if(!printableText.isEmpty()) {
                expectedCommand.append(printableText);
            }
        }
        awaitingEcho = true;
    }

    bool onTerminalContentUpdated(const QString &liveBeforeCursor,
                                  const QString &liveAfterCursor,
                                  bool gotLine)
    {
        if(!awaitingEcho) {
            return true;
        }
        if(!expectedValid || !gotLine || !liveAfterCursor.trimmed().isEmpty()) {
            return false;
        }
        bool hasLead = false;
        bool hasPrompt = false;
        const QString liveTyped = extractTypedCommand(liveBeforeCursor, &hasLead, &hasPrompt);
        if(hasPrompt && !hasLead && liveTyped == expectedCommand) {
            awaitingEcho = false;
            return true;
        }
        return false;
    }
};

// Safely computes the completion suffix to send when accepting an autocomplete suggestion.
// Never falls back to a stale popup prefix if the live terminal line changed or echo is pending.
inline QString computeAutoCompleteSuffix(const QString &command,
                                         const QString &popupTypedPrefix,
                                         const QString &liveBeforeCursor,
                                         const QString &liveAfterCursor,
                                         bool pendingRefreshOrEcho,
                                         bool *outValid = nullptr)
{
    if(outValid) {
        *outValid = false;
    }
    if(pendingRefreshOrEcho || command.isEmpty() || popupTypedPrefix.isEmpty()) {
        return QString();
    }
    if(!liveAfterCursor.trimmed().isEmpty()) {
        return QString();
    }
    bool hasLead = false;
    const QString liveTyped = extractTypedCommand(liveBeforeCursor, &hasLead);
    if(hasLead || liveTyped.isEmpty()) {
        return QString();
    }
    // Live screen text must still match the prefix the popup was computed for
    if(liveTyped != popupTypedPrefix) {
        return QString();
    }
    if(!command.startsWith(liveTyped, Qt::CaseSensitive)) {
        return QString();
    }
    if(outValid) {
        *outValid = true;
    }
    return command.mid(liveTyped.size());
}

inline double computeEntryScore(const WoCommandHistoryEntry &entry,
                                const QString &sessionKey,
                                qint64 nowEpochSecs)
{
    double score = 0.0;
    if(!sessionKey.isEmpty() && entry.sessions.contains(sessionKey)) {
        score += 1000.0;
    }
    score += std::log2(static_cast<double>(qMax(1, entry.count)) + 1.0) * 40.0;
    const qint64 ageSecs = qMax<qint64>(0, nowEpochSecs - entry.lastUsed);
    const double ageDays = static_cast<double>(ageSecs) / 86400.0;
    score += 30.0 / (1.0 + ageDays / 7.0);
    return score;
}

inline QList<WoCommandSuggestion> filterAndRankSuggestions(const QList<WoCommandHistoryEntry> &entries,
                                                           const QString &typedPrefix,
                                                           const QString &sessionKey,
                                                           qint64 nowEpochSecs,
                                                           int maxResults = 8)
{
    QList<WoCommandSuggestion> out;
    if(typedPrefix.size() < 2 || maxResults <= 0) {
        return out;
    }

    struct Scored {
        WoCommandSuggestion sug;
        double score;
        qint64 lastUsed;
    };
    QList<Scored> matches;
    for(int i = 0; i < entries.size(); ++i) {
        const WoCommandHistoryEntry &e = entries.at(i);
        if(e.command.size() <= typedPrefix.size()) {
            continue;
        }
        if(!e.command.startsWith(typedPrefix, Qt::CaseSensitive)) {
            continue;
        }
        Scored s;
        s.sug.command = e.command;
        s.sug.count = e.count;
        s.sug.fromCurrentSession = !sessionKey.isEmpty() && e.sessions.contains(sessionKey);
        s.score = computeEntryScore(e, sessionKey, nowEpochSecs);
        s.lastUsed = e.lastUsed;
        matches.append(s);
    }

    std::sort(matches.begin(), matches.end(), [](const Scored &a, const Scored &b) {
        if(a.score != b.score) {
            return a.score > b.score;
        }
        if(a.lastUsed != b.lastUsed) {
            return a.lastUsed > b.lastUsed;
        }
        return a.sug.command.size() < b.sug.command.size();
    });

    const int n = qMin(maxResults, matches.size());
    out.reserve(n);
    for(int i = 0; i < n; ++i) {
        out.append(matches.at(i).sug);
    }
    return out;
}

} // namespace WoCommandHistoryUtil

class QWoCommandHistory : public QObject
{
    Q_OBJECT
public:
    static QWoCommandHistory *instance();

    void recordCommand(const QString &rawCommand, const QString &sessionKey);
    QList<WoCommandSuggestion> suggest(const QString &typedPrefix,
                                       const QString &sessionKey,
                                       int maxResults = 8) const;
    int entryCount() const;
    void clear();
    void flushNow();

private:
    explicit QWoCommandHistory(QObject *parent = nullptr);
    ~QWoCommandHistory() override;

    QString storagePath() const;
    void load();
    void save();
    void scheduleSave();
    void trimIfNeeded();

private:
    QList<WoCommandHistoryEntry> m_entries;
    QHash<QString, int> m_indexByCmd;
    QPointer<QTimer> m_saveTimer;
    bool m_dirty;
};
