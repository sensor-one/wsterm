/*******************************************************************************************
*
* Open-source SSH terminal working-directory resolver for FOSTerm (derived from WoTerm).
* Licensed under the Apache License, Version 2.0.
*
*******************************************************************************************/

#pragma once

#include <QDir>
#include <QRegularExpression>
#include <QString>
#include <QStringList>
#include <QVector>

namespace SshPathResolver {

inline bool isIconOrSeparatorGlyph(QChar ch)
{
    const ushort u = ch.unicode();
    // Private Use Area (NerdFont / Powerline / Devicons) + Surrogate pairs (Emoji / Supplementary PUA)
    if((u >= 0xE000 && u <= 0xF8FF) || ch.isHighSurrogate() || ch.isLowSurrogate()) {
        return true;
    }
    // Box drawing / geometric / dingbat / misc symbol separators used in modern prompts
    if((u >= 0x2500 && u <= 0x259F) || (u >= 0x2300 && u <= 0x23FF)) {
        return true;
    }
    return false;
}

inline QString sanitizeRemotePath(const QString &raw)
{
    QString p = raw.trimmed();
    if(p.isEmpty()) {
        return QString();
    }
    // Normalize escaped tilde from Bash 5.x "${PWD/#$HOME/\~}"
    if(p == QStringLiteral("\\~") || p.startsWith(QStringLiteral("\\~/"))) {
        p.remove(0, 1);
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
    // Reject truncated ellipsis paths (e.g. fish/starship ".../foo" or U+2026 ".../foo")
    if(p.contains(QStringLiteral("...")) || p.contains(QChar(0x2026))) {
        return QString();
    }
    for(int i = 0; i < p.size(); ++i) {
        const QChar ch = p.at(i);
        if(ch.unicode() < 0x20 || ch == QLatin1Char(';') || ch == QLatin1Char('|')
           || ch == QLatin1Char('&') || ch == QLatin1Char('<') || ch == QLatin1Char('>')
           || ch == QLatin1Char('`') || ch == QLatin1Char('\n') || ch == QLatin1Char('\r')
           || isIconOrSeparatorGlyph(ch)) {
            return QString();
        }
    }
    if(p.size() > 1 && p.endsWith(QLatin1Char('/'))) {
        p.chop(1);
    }
    return p;
}

namespace Detail {

inline bool isPromptDelimiterChar(QChar ch)
{
    const ushort u = ch.unicode();
    return ch == QLatin1Char('$') || ch == QLatin1Char('#') || ch == QLatin1Char('%')
        || ch == QLatin1Char('>') || u == 0x276F /* heavy > */ || u == 0x279C /* arrow */
        || u == 0x03BB /* lambda */;
}

inline bool isDistinctivePromptGlyph(QChar ch)
{
    const ushort u = ch.unicode();
    return u == 0x276F || u == 0x279C || u == 0x03BB;
}

// Finds the index of the shell prompt delimiter separating prompt prefix from typed command.
// Returns -1 if no plausible prompt delimiter is found.
inline int findPromptDelimiterIndex(const QString &trimmed, bool requireDistinctiveOrPua)
{
    const int len = trimmed.size();
    if(len == 0) {
        return -1;
    }

    bool hasPuaBefore = false;
    int fallbackIdx = -1;

    for(int i = 0; i < len; ++i) {
        const QChar ch = trimmed.at(i);
        if(isIconOrSeparatorGlyph(ch)) {
            hasPuaBefore = true;
            continue;
        }
        if(!isPromptDelimiterChar(ch)) {
            continue;
        }
        const bool nextOk = (i + 1 == len) || trimmed.at(i + 1).isSpace();
        if(!nextOk) {
            continue;
        }
        // Skip shell append/fd redirections like ">>" or "2>"
        if(ch == QLatin1Char('>') && i > 0) {
            const QChar prev = trimmed.at(i - 1);
            if(prev == QLatin1Char('>') || prev.isDigit()) {
                continue;
            }
        }
        if(isDistinctivePromptGlyph(ch)) {
            return i;
        }
        const bool prevBoundary = (i > 0) && (trimmed.at(i - 1).isSpace()
            || trimmed.at(i - 1) == QLatin1Char(']') || trimmed.at(i - 1) == QLatin1Char(')')
            || isIconOrSeparatorGlyph(trimmed.at(i - 1)));
        if(prevBoundary) {
            if(hasPuaBefore) {
                return i;
            }
            if(!requireDistinctiveOrPua && fallbackIdx < 0) {
                fallbackIdx = i;
            }
        }
    }
    return fallbackIdx;
}

inline QString extractPathFromSegments(const QString &prefix)
{
    // Split on NerdFont / Powerline / icon glyphs first so paths containing spaces stay intact.
    QStringList segments;
    QString cur;
    for(int i = 0; i < prefix.size(); ++i) {
        const QChar ch = prefix.at(i);
        if(isIconOrSeparatorGlyph(ch)) {
            if(!cur.trimmed().isEmpty()) {
                segments.append(cur.trimmed());
            }
            cur.clear();
        }else{
            cur.append(ch);
        }
    }
    if(!cur.trimmed().isEmpty()) {
        segments.append(cur.trimmed());
    }

    // Prefer exact full segment match (handles paths with spaces like "/var/log/my app")
    for(int i = segments.size() - 1; i >= 0; --i) {
        QString candidate = sanitizeRemotePath(segments.at(i));
        if(!candidate.isEmpty()) {
            return candidate;
        }
    }

    // Fallback: whitespace-separated tokens inside segments (e.g. "skdong ~/work 11:04" or "~/work (main)")
    for(int i = segments.size() - 1; i >= 0; --i) {
        const QStringList toks = segments.at(i).split(QRegularExpression(QStringLiteral("\\s+")), QString::SkipEmptyParts);
        for(int j = toks.size() - 1; j >= 0; --j) {
            QString candidate = sanitizeRemotePath(toks.at(j));
            if(!candidate.isEmpty()) {
                return candidate;
            }
        }
    }
    return QString();
}

} // namespace Detail

// Extracts remote working directory from a visible shell prompt line such as:
//   ubuntu@VM-0-13-ubuntu:~/work/app$ ls -la
//   root@server:/var/log/nginx#
//   [root@centos /etc/nginx]#
//   [ubuntu@vm ~/projects]$
//   (venv) ubuntu@host:/opt/my app$
//   /var/log/nginx #
//   <icon> skdong <sep> ~/work <sep> <clock> 11:04 <sep> > ls
//   skdong ~/work 11:04 > git status
inline QString parsePromptLinePath(const QString &line)
{
    const QString trimmed = line.trimmed();
    if(trimmed.isEmpty()) {
        return QString();
    }

    // 1. Classic user@host:/path or user@host:~/path before prompt char ($, #, %, >, U+276F, U+279C)
    static const QRegularExpression rxColonPrompt(
        QStringLiteral("[A-Za-z0-9._-]+@[A-Za-z0-9._-]+\\s*:\\s*(\\\\?~(?:/[^$#%>\\x{276F}\\x{279C}]*)?|/[^$#%>\\x{276F}\\x{279C}]*?)\\s*(?:\\([^)]*\\)\\s*)?[$#%>\\x{276F}\\x{279C}](?:\\s|$)"));
    QRegularExpressionMatch m1 = rxColonPrompt.match(trimmed);
    if(m1.hasMatch()) {
        QString candidate = sanitizeRemotePath(m1.captured(1));
        if(!candidate.isEmpty()) {
            return candidate;
        }
    }

    // 2. Bracketed CentOS/RHEL style: [user@host /etc/nginx]# or [user@host ~/dir]$
    static const QRegularExpression rxBracketPrompt(
        QStringLiteral("\\[[^\\]\\s]+\\s+(\\\\?~(?:/[^\\]]*)?|/[^\\]]*)\\]\\s*[$#%>\\x{276F}\\x{279C}](?:\\s|$)"));
    QRegularExpressionMatch m2 = rxBracketPrompt.match(trimmed);
    if(m2.hasMatch()) {
        QString candidate = sanitizeRemotePath(m2.captured(1));
        if(!candidate.isEmpty()) {
            return candidate;
        }
    }

    // 3. Path-first minimal prompt: "~/work/app $" or "/etc/nginx #"
    static const QRegularExpression rxBarePrompt(
        QStringLiteral("^(?:\\([^)]*\\)\\s*)?(\\\\?~(?:/[^$#%>\\x{276F}\\x{279C}]*)?|/[^$#%>\\x{276F}\\x{279C}]*?)\\s+[$#%>\\x{276F}\\x{279C}](?:\\s|$)"));
    QRegularExpressionMatch m3 = rxBarePrompt.match(trimmed);
    if(m3.hasMatch()) {
        QString candidate = sanitizeRemotePath(m3.captured(1));
        if(!candidate.isEmpty()) {
            return candidate;
        }
    }

    // 4. Modern multi-segment / Starship / Powerline / Oh-My-Zsh prompts
    //    Requires either a distinctive prompt glyph (U+276F, U+279C, U+03BB) or PUA/Powerline glyphs,
    //    OR a short badge-style prefix ending at a prompt delimiter (e.g. "skdong ~/work 11:04 >").
    int delimIdx = Detail::findPromptDelimiterIndex(trimmed, true);
    if(delimIdx < 0) {
        // Allow plain-ASCII Starship style when prefix ends with a time/user/path badge before '>' / '$' / '#' / '%'
        static const QRegularExpression rxTimePrompt(
            QStringLiteral("^(.+\\b\\d{1,2}:\\d{2}(?::\\d{2})?)\\s*[$#%>](?:\\s|$)"));
        QRegularExpressionMatch mt = rxTimePrompt.match(trimmed);
        if(mt.hasMatch()) {
            QString candidate = Detail::extractPathFromSegments(mt.captured(1));
            if(!candidate.isEmpty()) {
                return candidate;
            }
        }
        return QString();
    }
    if(delimIdx > 0) {
        const QString prefix = trimmed.left(delimIdx);
        QString candidate = Detail::extractPathFromSegments(prefix);
        if(!candidate.isEmpty()) {
            return candidate;
        }
    }

    return QString();
}

// Extracts the short directory basename from RHEL/CentOS/Rocky \W prompts or truncated prompts:
//   [root@host-10-190-127-33 home]#   -> "home"
//   [root@host-10-190-127-33 ~]#      -> "~"
//   <icon> skdong <sep> .../nginx >   -> "nginx"
inline QString parsePromptShortBasename(const QString &line)
{
    const QString trimmed = line.trimmed();
    if(trimmed.isEmpty()) {
        return QString();
    }

    // 1. Bracketed RHEL/CentOS/Rocky prompt: [user@host basename]# or [user@host basename]$
    static const QRegularExpression rxBracketBase(
        QStringLiteral("^\\s*(?:\\([^)]*\\)\\s*)?\\[[^\\]\\s]+\\s+([^\\]\\s/]+|~|/)\\]\\s*[$#%>\\x{276F}\\x{279C}](?:\\s|$)"));
    QRegularExpressionMatch m1 = rxBracketBase.match(trimmed);
    if(m1.hasMatch()) {
        return m1.captured(1).trimmed();
    }

    // 2. Truncated ellipsis path in modern prompts: ".../conf.d" or "\u2026/conf.d"
    const int delimIdx = Detail::findPromptDelimiterIndex(trimmed, true);
    if(delimIdx > 0) {
        const QString prefix = trimmed.left(delimIdx);
        static const QRegularExpression rxEllipsis(
            QStringLiteral("(?:\\.\\.\\.|\\x{2026})/([^\\s/\\x{E000}-\\x{F8FF}]+)"));
        QRegularExpressionMatch m2 = rxEllipsis.match(prefix);
        if(m2.hasMatch()) {
            return m2.captured(1).trimmed();
        }
    }
    return QString();
}

// Extracts the target directory argument from a prompt line that executed a simple `cd` / `pushd` command.
// Only matches lines with a shell prompt prefix before the command so arbitrary program output is ignored.
inline QString extractCdTargetFromLine(const QString &line)
{
    const QString trimmed = line.trimmed();
    if(trimmed.isEmpty()) {
        return QString();
    }

    // Find prompt delimiter separating prompt prefix from command text.
    // Prefer complete classic prompts first so redirection '>' inside commands is never matched.
    int delimIdx = -1;
    static const QRegularExpression rxNoSpaceDelim(
        QStringLiteral("^(?:\\([^)]*\\)\\s*)?(?:\\[[^\\]]+\\]|[A-Za-z0-9._-]+@[A-Za-z0-9._-]+\\s*:[^$#%>\\x{276F}\\x{279C}]*?)\\s*([$#%>\\x{276F}\\x{279C}])(?:\\s+|$)"));
    QRegularExpressionMatch md = rxNoSpaceDelim.match(trimmed);
    if(md.hasMatch()) {
        delimIdx = md.capturedStart(1);
    }
    if(delimIdx <= 0) {
        delimIdx = Detail::findPromptDelimiterIndex(trimmed, false);
    }
    if(delimIdx <= 0 || delimIdx + 1 >= trimmed.size()) {
        return QString();
    }

    QString cmd = trimmed.mid(delimIdx + 1).trimmed();
    if(cmd.isEmpty()) {
        return QString();
    }
    // Reject compound/chained commands or shell expansions to avoid wrong guesses
    for(int i = 0; i < cmd.size(); ++i) {
        const QChar ch = cmd.at(i);
        if(ch == QLatin1Char(';') || ch == QLatin1Char('|') || ch == QLatin1Char('&')
           || ch == QLatin1Char('`') || ch == QLatin1Char('<') || ch == QLatin1Char('>')) {
            return QString();
        }
        if(ch == QLatin1Char('$') && i + 1 < cmd.size() && cmd.at(i + 1) == QLatin1Char('(')) {
            return QString();
        }
    }

    QString rest;
    if(cmd == QStringLiteral("cd")) {
        return QStringLiteral("~");
    }
    if(cmd.startsWith(QStringLiteral("cd ")) || cmd.startsWith(QStringLiteral("cd\t"))) {
        rest = cmd.mid(2).trimmed();
    }else if(cmd.startsWith(QStringLiteral("pushd ")) || cmd.startsWith(QStringLiteral("pushd\t"))) {
        rest = cmd.mid(5).trimmed();
    }else{
        return QString();
    }

    // Strip optional cd flags (-L, -P, --)
    while(rest.startsWith(QStringLiteral("-L ")) || rest.startsWith(QStringLiteral("-P "))
          || rest.startsWith(QStringLiteral("-- "))) {
        int sp = rest.indexOf(QLatin1Char(' '));
        rest = rest.mid(sp + 1).trimmed();
    }
    if(rest.isEmpty()) {
        return QStringLiteral("~");
    }

    // Parse first shell argument (supporting single/double quotes and backslash-escaped spaces)
    QString arg;
    if(rest.startsWith(QLatin1Char('\''))) {
        int end = rest.indexOf(QLatin1Char('\''), 1);
        if(end < 0) {
            return QString();
        }
        arg = rest.mid(1, end - 1);
    }else if(rest.startsWith(QLatin1Char('"'))) {
        for(int i = 1; i < rest.size(); ++i) {
            QChar c = rest.at(i);
            if(c == QLatin1Char('\\') && i + 1 < rest.size()) {
                arg.append(rest.at(++i));
            }else if(c == QLatin1Char('"')) {
                break;
            }else{
                arg.append(c);
            }
        }
    }else{
        for(int i = 0; i < rest.size(); ++i) {
            QChar c = rest.at(i);
            if(c == QLatin1Char('\\') && i + 1 < rest.size()) {
                arg.append(rest.at(++i));
            }else if(c.isSpace()) {
                break;
            }else{
                arg.append(c);
            }
        }
    }
    // Reject unexpanded shell variables like "$DIR"
    if(arg.contains(QLatin1Char('$')) || arg.contains(QLatin1Char('*')) || arg.contains(QLatin1Char('?'))) {
        return QString();
    }
    return arg;
}

inline QString applyCdTarget(const QString &basePath, const QString &prevPath, const QString &cdTarget)
{
    const QString t = cdTarget.trimmed();
    if(t.isEmpty() || t == QStringLiteral("~")) {
        return QStringLiteral("~");
    }
    if(t == QStringLiteral("-")) {
        return sanitizeRemotePath(prevPath);
    }
    if(t.startsWith(QLatin1Char('~')) && !t.startsWith(QStringLiteral("~/"))) {
        // "cd ~user" targets another user's home which cannot be resolved safely
        return QString();
    }
    if(t.startsWith(QStringLiteral("~/"))) {
        QString sub = QDir::cleanPath(t.mid(2));
        if(sub == QStringLiteral(".") || sub.isEmpty()) {
            return QStringLiteral("~");
        }
        if(sub == QStringLiteral("..") || sub.startsWith(QStringLiteral("../"))) {
            return QString();
        }
        return sanitizeRemotePath(QStringLiteral("~/") + sub);
    }
    if(t.startsWith(QLatin1Char('/'))) {
        return sanitizeRemotePath(QDir::cleanPath(t));
    }

    // Relative target resolved against basePath
    const QString base = sanitizeRemotePath(basePath);
    if(base.isEmpty()) {
        return QString();
    }
    if(base.startsWith(QLatin1Char('/'))) {
        return sanitizeRemotePath(QDir::cleanPath(base + QLatin1Char('/') + t));
    }
    if(base == QStringLiteral("~") || base.startsWith(QStringLiteral("~/"))) {
        QString relBase = (base == QStringLiteral("~")) ? QString() : base.mid(2);
        QString combined = relBase.isEmpty() ? t : (relBase + QLatin1Char('/') + t);
        QString cleaned = QDir::cleanPath(combined);
        if(cleaned == QStringLiteral(".") || cleaned.isEmpty()) {
            return QStringLiteral("~");
        }
        if(cleaned == QStringLiteral("..") || cleaned.startsWith(QStringLiteral("../"))) {
            // Crossing above "~" without knowing the literal $HOME path cannot be guessed safely
            return QString();
        }
        return sanitizeRemotePath(QStringLiteral("~/") + cleaned);
    }
    return QString();
}

inline bool pathMatchesBasename(const QString &fullPath, const QString &shortBase)
{
    const QString p = sanitizeRemotePath(fullPath);
    const QString b = shortBase.trimmed();
    if(p.isEmpty() || b.isEmpty()) {
        return false;
    }
    if(b == QStringLiteral("~")) {
        return p == QStringLiteral("~");
    }
    if(b == QStringLiteral("/")) {
        return p == QStringLiteral("/");
    }
    int slash = p.lastIndexOf(QLatin1Char('/'));
    if(slash >= 0) {
        return p.mid(slash + 1) == b;
    }
    return p == b;
}

namespace Detail {

inline bool isCdFailureLine(const QString &line)
{
    const QString trimmed = line.trimmed();
    if(trimmed.isEmpty()) {
        return false;
    }
    static const QRegularExpression rxCdErrorPrefix(
        QStringLiteral("^(?:-?(?:ba|z|da|k|a|c|tc|fi)?sh\\s*:\\s*)?(?:line\\s+\\d+\\s*:\\s*)?(?:\\d+\\s*:\\s*)?(?:cd|pushd)\\s*:"),
        QRegularExpression::CaseInsensitiveOption);
    if(rxCdErrorPrefix.match(trimmed).hasMatch()) {
        return true;
    }
    const QString low = trimmed.toLower();
    if(low.contains(QStringLiteral("permission denied"))
       || low.contains(QStringLiteral("no such file"))
       || low.contains(QStringLiteral("not a directory"))
       || low.contains(QStringLiteral("can't cd to"))
       || low.contains(QStringLiteral("cannot cd to"))
       || low.contains(QStringLiteral("too many arguments"))
       || low.contains(QStringLiteral("too many levels of symbolic links"))
       || low.contains(QStringLiteral("file name too long"))
       || low.contains(QStringLiteral("oldpwd not set"))
       || low.contains(QStringLiteral("home not set"))
       || low.contains(QStringLiteral("directory not found"))
       || low.contains(QStringLiteral("does not exist"))
       || low.contains(QStringLiteral("access denied"))
       || low.contains(QStringLiteral("access is denied"))
       || trimmed.contains(QString::fromUtf8("\xE6\xB2\xA1\xE6\x9C\x89\xE9\x82\xA3\xE4\xB8\xAA\xE6\x96\x87\xE4\xBB\xB6"))
       || trimmed.contains(QString::fromUtf8("\xE6\x9D\x83\xE9\x99\x90\xE4\xB8\x8D\xE5\xA4\x9F"))
       || trimmed.contains(QString::fromUtf8("\xE4\xB8\x8D\xE6\x98\xAF\xE7\x9B\xAE\xE5\xBD\x95"))) {
        return true;
    }
    return false;
}

} // namespace Detail

// The cursor line can still become the next command. A redraw above it may have
// a newer ID, so never advance the consumed range past the live prompt.
inline qint64 lastCompletedLineId(const QVector<qint64> &ids)
{
    qint64 last = -1;
    for(int i = 0; i + 1 < ids.size(); ++i) {
        if(ids.at(i) > 0 && (ids.last() <= 0 || ids.at(i) < ids.last())) {
            last = qMax(last, ids.at(i));
        }
    }
    return last;
}

// Per-session path tracking state so repeated probes remain idempotent across terminal reflows
// while preserving previous working directory for `cd -` even after earlier lines are skipped.
struct PathTrackerState {
    QString currentPath;
    QString prevPath;
    qint64 lastProcessedLineId;
    bool currentIsOsc;

    PathTrackerState()
        : lastProcessedLineId(-1)
        , currentIsOsc(false)
    {
    }

    void reset()
    {
        currentPath.clear();
        prevPath.clear();
        lastProcessedLineId = -1;
        currentIsOsc = false;
    }

    void setOscPath(const QString &oscPath, qint64 maxConsumedLineId = -1)
    {
        const QString clean = sanitizeRemotePath(oscPath);
        if(!clean.isEmpty()) {
            if(!currentPath.isEmpty() && currentPath != clean) {
                prevPath = currentPath;
            }
            currentPath = clean;
            currentIsOsc = true;
        }
        if(maxConsumedLineId > lastProcessedLineId) {
            lastProcessedLineId = maxConsumedLineId;
        }
    }
};

// Resolves remote directory using live prompt parsing, recent screen `cd` history + basename
// cross-verification (for RHEL/Rocky/CentOS \W short prompts without OSC), and cached OSC fallback.
// When lineIds and inOutLastProcessedLineId are provided, previously consumed logical lines are
// skipped so repeated probes (including after width reflow) never re-apply a historical `cd`.
// When inOutPrevPath is provided, the previous working directory is preserved across probes for `cd -`.
inline QString resolvePathFromScreenLinesWithAnchors(const QString &cachedOscPath,
                                                     const QStringList &recentLines,
                                                     const QVector<qint64> &lineIds,
                                                     qint64 *inOutLastProcessedLineId,
                                                     bool cachedIsAuthoritativeOsc = false,
                                                     QString *inOutPrevPath = nullptr)
{
    const QString cached = sanitizeRemotePath(cachedOscPath);
    if(recentLines.isEmpty()) {
        return cached;
    }

    const bool hasAnchors = (inOutLastProcessedLineId != nullptr && lineIds.size() == recentLines.size());
    // IDs are allocated for the screen lifetime. Only a session reset clears the anchor.
    const qint64 skipUpTo = hasAnchors ? *inOutLastProcessedLineId : -1;

    auto markPreviousLinesConsumed = [&]() {
        if(!hasAnchors) {
            return;
        }
        *inOutLastProcessedLineId = qMax(*inOutLastProcessedLineId, lastCompletedLineId(lineIds));
    };

    QString tracked = cached.isEmpty() ? QStringLiteral("~") : cached;
    QString prevTracked = inOutPrevPath ? sanitizeRemotePath(*inOutPrevPath) : QString();

    const QString curLine = recentLines.last();
    const QString livePromptPath = parsePromptLinePath(curLine);
    if(!livePromptPath.isEmpty()) {
        if(!cached.isEmpty() && cached != livePromptPath) {
            prevTracked = cached;
        }
        if(inOutPrevPath && !prevTracked.isEmpty()) {
            *inOutPrevPath = prevTracked;
        }
        markPreviousLinesConsumed();
        return livePromptPath;
    }

    const QString curBase = parsePromptShortBasename(curLine);
    // Do not adopt an unconfirmed pending `cd` target before a new prompt has arrived.
    if(curBase.isEmpty()) {
        return cached;
    }

    // Keep trusted OSC path priority when it already agrees with the live prompt's short basename.
    if(cachedIsAuthoritativeOsc && !cached.isEmpty() && pathMatchesBasename(cached, curBase)) {
        markPreviousLinesConsumed();
        return cached;
    }

    bool confirmedCd = false;

    bool pendingCd = false;
    bool pendingCdFailed = false;
    bool pendingCdIsDash = false;
    bool pendingCdSawUnexpectedOutput = false;
    QString pendingCdTarget;
    QString pendingCdPreTracked;

    auto commitPendingCdOnPrompt = [&](const QString &promptBase) {
        if(!pendingCd) {
            return;
        }
        const bool sameBaseAsBefore = pathMatchesBasename(pendingCdPreTracked, promptBase);
        const bool targetMatchesPrompt = pathMatchesBasename(pendingCdTarget, promptBase);
        if(!pendingCdFailed && targetMatchesPrompt && !(sameBaseAsBefore && pendingCdSawUnexpectedOutput)) {
            if(tracked != pendingCdTarget) {
                prevTracked = tracked;
            }
            tracked = pendingCdTarget;
            confirmedCd = true;
        }
        pendingCd = false;
        pendingCdFailed = false;
        pendingCdSawUnexpectedOutput = false;
        pendingCdTarget.clear();
        pendingCdPreTracked.clear();
    };

    for(int i = 0; i + 1 < recentLines.size(); ++i) {
        if(hasAnchors && lineIds.at(i) > 0 && lineIds.at(i) <= skipUpTo) {
            continue;
        }
        const QString &ln = recentLines.at(i);
        const QString linePath = parsePromptLinePath(ln);
        const QString lineBase = parsePromptShortBasename(ln);

        if(!linePath.isEmpty()) {
            pendingCd = false;
            pendingCdFailed = false;
            pendingCdSawUnexpectedOutput = false;
            pendingCdTarget.clear();
            pendingCdPreTracked.clear();
            if(tracked != linePath) {
                prevTracked = tracked;
                tracked = linePath;
            }
        }else if(!lineBase.isEmpty()) {
            commitPendingCdOnPrompt(lineBase);
        }else if(pendingCd) {
            if(Detail::isCdFailureLine(ln)) {
                pendingCdFailed = true;
            }else if(!ln.trimmed().isEmpty() && !(pendingCdIsDash && ln.trimmed() == pendingCdTarget)) {
                // A successful "cd -" prints OLDPWD, even when both directories have the same basename.
                pendingCdSawUnexpectedOutput = true;
            }
            continue;
        }

        const QString cdTarget = extractCdTargetFromLine(ln);
        if(!cdTarget.isEmpty()) {
            const bool isAbsOrHome = (cdTarget == QStringLiteral("~")
                                      || cdTarget.startsWith(QStringLiteral("~/"))
                                      || cdTarget.startsWith(QLatin1Char('/')));
            // Skip stale relative `cd` lines from an earlier directory that was already applied into `cached`
            if(!isAbsOrHome && !lineBase.isEmpty() && !pathMatchesBasename(tracked, lineBase)) {
                continue;
            }
            const QString nextPath = applyCdTarget(tracked, prevTracked, cdTarget);
            if(!nextPath.isEmpty()) {
                pendingCd = true;
                pendingCdFailed = false;
                pendingCdIsDash = (cdTarget == QStringLiteral("-"));
                pendingCdSawUnexpectedOutput = false;
                pendingCdTarget = nextPath;
                pendingCdPreTracked = tracked;
            }
        }
    }

    commitPendingCdOnPrompt(curBase);
    markPreviousLinesConsumed();

    if(inOutPrevPath && !prevTracked.isEmpty()) {
        *inOutPrevPath = prevTracked;
    }

    if(confirmedCd && pathMatchesBasename(tracked, curBase)) {
        return tracked;
    }
    if(!cached.isEmpty() && pathMatchesBasename(cached, curBase)) {
        return cached;
    }
    if(curBase == QStringLiteral("~") || curBase == QStringLiteral("/")) {
        return curBase;
    }
    return QString();
}

inline QString resolvePathWithTracker(PathTrackerState &state,
                                      const QStringList &recentLines,
                                      const QVector<qint64> &lineIds)
{
    const QString detected = resolvePathFromScreenLinesWithAnchors(
        state.currentPath, recentLines, lineIds,
        &state.lastProcessedLineId, state.currentIsOsc, &state.prevPath);
    if(!detected.isEmpty() && detected != state.currentPath) {
        if(!state.currentPath.isEmpty() && state.prevPath.isEmpty()) {
            state.prevPath = state.currentPath;
        }
        state.currentPath = detected;
        state.currentIsOsc = false;
    }
    return detected;
}

inline QString resolvePathFromScreenLines(const QString &cachedOscPath,
                                          const QStringList &recentLines,
                                          bool cachedIsAuthoritativeOsc = false)
{
    return resolvePathFromScreenLinesWithAnchors(
        cachedOscPath, recentLines, QVector<qint64>(), nullptr, cachedIsAuthoritativeOsc, nullptr);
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
