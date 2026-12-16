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
inline QString extractTypedCommand(const QString &lineBeforeCursor, bool *outHasLeadingSpace = nullptr)
{
    if(outHasLeadingSpace) {
        *outHasLeadingSpace = false;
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

    int delimIdx = SshPathResolver::Detail::findPromptDelimiterIndex(ltrimmed, false);
    if(delimIdx <= 0) {
        // Classic prompts without space before delimiter:
        //   user@host:/path$ cmd
        //   [user@host dir]# cmd
        //   PS C:\Users\foo> cmd   /   C:\Users\foo> cmd
        static const QRegularExpression rxClassicDelim(
            QStringLiteral("^(?:\\([^)]*\\)\\s*)?(?:\\[[^\\]]+\\]|[A-Za-z0-9._-]+@[A-Za-z0-9._-]+:[^\\s$#%>]*|(?:PS\\s+)?[A-Za-z]:\\\\[^>]*)\\s*([$#%>\\x{276F}\\x{279C}])(?:\\s|$)"));
        QRegularExpressionMatch md = rxClassicDelim.match(ltrimmed);
        if(md.hasMatch()) {
            delimIdx = md.capturedStart(1);
        }
    }
    if(delimIdx <= 0 || delimIdx + 1 >= ltrimmed.size()) {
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

    static const QRegularExpression rxSensitiveCmd(
        QStringLiteral("(?:^|\\s)(?:sshpass\\s+-p|chpasswd|mysql(?:dump)?\\b.*(?:\\s-p\\S|--password=\\S)|mariadb\\b.*(?:\\s-p\\S|--password=\\S)|curl\\b.*\\s(?:-u|--user)\\s+\\S+:\\S+)"),
        QRegularExpression::CaseInsensitiveOption);
    if(rxSensitiveCmd.match(cmd).hasMatch()) {
        return true;
    }

    return false;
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
