/*******************************************************************************************
*
* Open-source SSH terminal working-directory resolver for FOSTerm (derived from WoTerm).
* Licensed under the Apache License, Version 2.0.
*
*******************************************************************************************/

#pragma once

#include <QRegularExpression>
#include <QString>

namespace SshPathResolver {

inline QString sanitizeRemotePath(const QString &raw)
{
    QString p = raw.trimmed();
    if(p.isEmpty()) {
        return QString();
    }
    // Strip trailing prompt punctuation if accidentally attached
    while(p.endsWith(QLatin1Char(']')) || p.endsWith(QLatin1Char(')')) || p.endsWith(QLatin1Char(':'))) {
        p.chop(1);
        p = p.trimmed();
    }
    if(p.isEmpty()) {
        return QString();
    }
    // Must be absolute ("/...") or home-relative ("~" or "~/...")
    const bool validPrefix = (p == QStringLiteral("~"))
                          || p.startsWith(QStringLiteral("~/"))
                          || p.startsWith(QLatin1Char('/'));
    if(!validPrefix) {
        return QString();
    }
    // Reject truncated ellipsis paths (e.g. fish/oh-my-zsh ".../foo") or control/shell metacharacters
    if(p.contains(QStringLiteral("..."))) {
        return QString();
    }
    for(int i = 0; i < p.size(); ++i) {
        const QChar ch = p.at(i);
        if(ch.unicode() < 0x20 || ch == QLatin1Char(';') || ch == QLatin1Char('|')
           || ch == QLatin1Char('&') || ch == QLatin1Char('<') || ch == QLatin1Char('>')
           || ch == QLatin1Char('`') || ch == QLatin1Char('\n') || ch == QLatin1Char('\r')) {
            return QString();
        }
    }
    if(p.size() > 1 && p.endsWith(QLatin1Char('/'))) {
        p.chop(1);
    }
    return p;
}

// Extracts remote working directory from a visible shell prompt line such as:
//   ubuntu@VM-0-13-ubuntu:~/work/app$ ls -la
//   root@server:/var/log/nginx#
//   [root@centos /etc/nginx]#
//   [ubuntu@vm ~/projects]$
//   (venv) ubuntu@host:/opt/my app$
//   /var/log/nginx #
inline QString parsePromptLinePath(const QString &line)
{
    const QString trimmed = line.trimmed();
    if(trimmed.isEmpty()) {
        return QString();
    }

    // 1. Classic user@host:/path or user@host:~/path before prompt char ($, #, %, >, ❯, ➜)
    //    Capture path lazily up to the prompt symbol so typed commands after "$ " are ignored.
    static const QRegularExpression rxColonPrompt(
        QStringLiteral("[A-Za-z0-9._-]+@[A-Za-z0-9._-]+\\s*:\\s*(~(?:/[^$#%>\\x{276F}\\x{279C}]*)?|/[^$#%>\\x{276F}\\x{279C}]*?)\\s*(?:\\([^)]*\\)\\s*)?[$#%>\\x{276F}\\x{279C}](?:\\s|$)"));
    QRegularExpressionMatch m1 = rxColonPrompt.match(trimmed);
    if(m1.hasMatch()) {
        QString candidate = sanitizeRemotePath(m1.captured(1));
        if(!candidate.isEmpty()) {
            return candidate;
        }
    }

    // 2. Bracketed CentOS/RHEL style: [user@host /etc/nginx]# or [user@host ~/dir]$
    static const QRegularExpression rxBracketPrompt(
        QStringLiteral("\\[[^\\]\\s]+\\s+(~(?:/[^\\]]*)?|/[^\\]]*)\\]\\s*[$#%>\\x{276F}\\x{279C}](?:\\s|$)"));
    QRegularExpressionMatch m2 = rxBracketPrompt.match(trimmed);
    if(m2.hasMatch()) {
        QString candidate = sanitizeRemotePath(m2.captured(1));
        if(!candidate.isEmpty()) {
            return candidate;
        }
    }

    // 3. Path-first minimal prompt: "~/work/app $" or "/etc/nginx #"
    static const QRegularExpression rxBarePrompt(
        QStringLiteral("^(?:\\([^)]*\\)\\s*)?(~(?:/[^$#%>\\x{276F}\\x{279C}]*)?|/[^$#%>\\x{276F}\\x{279C}]*?)\\s+[$#%>\\x{276F}\\x{279C}](?:\\s|$)"));
    QRegularExpressionMatch m3 = rxBarePrompt.match(trimmed);
    if(m3.hasMatch()) {
        QString candidate = sanitizeRemotePath(m3.captured(1));
        if(!candidate.isEmpty()) {
            return candidate;
        }
    }

    return QString();
}

// Selects the best path between cached OSC path (OSC 7 or OSC 0/2 title) and live prompt line path.
inline QString selectBestRemotePath(const QString &cachedOscPath, const QString &cursorLineText)
{
    const QString livePromptPath = parsePromptLinePath(cursorLineText);
    const QString cached = sanitizeRemotePath(cachedOscPath);
    if(!livePromptPath.isEmpty()) {
        return livePromptPath;
    }
    return cached;
}

// Builds a shell-safe "cd ..." command for restoring remote working directory on reconnect.
// Rejects control/shell-injection characters and POSIX-single-quotes paths (preserving ~/ expansion).
inline QByteArray buildSafeCdCommand(const QString &remotePath)
{
    const QString clean = sanitizeRemotePath(remotePath);
    if(clean.isEmpty()) {
        return QByteArray();
    }
    auto shellQuote = [](const QString &s) -> QString {
        QString escaped = s;
        escaped.replace(QLatin1Char('\''), QStringLiteral("'\\''"));
        return QLatin1Char('\'') + escaped + QLatin1Char('\'');
    };
    if(clean == QStringLiteral("~")) {
        return QByteArray("cd ~");
    }
    if(clean.startsWith(QStringLiteral("~/"))) {
        return (QStringLiteral("cd ~/") + shellQuote(clean.mid(2))).toUtf8();
    }
    return (QStringLiteral("cd ") + shellQuote(clean)).toUtf8();
}

} // namespace SshPathResolver
