/*******************************************************************************************
*
* Open-source command dispatch, encoding, and RDP defaults helpers for FOSTerm.
* Licensed under the Apache License, Version 2.0.
*
*******************************************************************************************/

#pragma once

#include <QByteArray>
#include <QCoreApplication>
#include <QList>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QTextCodec>
#include <QVariantMap>

namespace WoCommandDispatch {

inline QByteArray encodeForCodec(const QString &text, const QString &codecName)
{
    const QString clean = codecName.trimmed();
    if(!clean.isEmpty() && clean.compare(QStringLiteral("UTF-8"), Qt::CaseInsensitive) != 0) {
        if(QTextCodec *codec = QTextCodec::codecForName(clean.toLatin1())) {
            return codec->fromUnicode(text);
        }
    }
    return text.toUtf8();
}

inline int hexDigitValue(QChar ch)
{
    const ushort u = ch.unicode();
    if(u >= '0' && u <= '9') {
        return u - '0';
    }
    if(u >= 'a' && u <= 'f') {
        return 10 + (u - 'a');
    }
    if(u >= 'A' && u <= 'F') {
        return 10 + (u - 'A');
    }
    return -1;
}

// Parses hex string like "AA 55 01 0D 0A", "0x03", "1b5b41", "aa,bb:cc" into raw bytes.
inline bool parseHexString(const QString &input, QByteArray *outBytes, QString *outError = nullptr)
{
    if(outBytes) {
        outBytes->clear();
    }
    auto isSep = [](QChar c) -> bool {
        return c.isSpace() || c == QLatin1Char(',') || c == QLatin1Char(':') || c == QLatin1Char('-');
    };
    QByteArray result;
    const int n = input.size();
    int i = 0;
    while(i < n) {
        while(i < n && isSep(input.at(i))) {
            ++i;
        }
        if(i >= n) {
            break;
        }
        int start = i;
        while(i < n && !isSep(input.at(i))) {
            ++i;
        }
        QString token = input.mid(start, i - start);
        if(token.startsWith(QLatin1String("0x"), Qt::CaseInsensitive)) {
            token = token.mid(2);
            if(token.isEmpty()) {
                if(outError) {
                    *outError = QCoreApplication::translate("WoCommandDispatch", "Empty hex token after 0x");
                }
                return false;
            }
        }
        if((token.size() % 2) != 0) {
            if(outError) {
                *outError = QCoreApplication::translate("WoCommandDispatch", "Hex payload must have an even number of hex digits");
            }
            return false;
        }
        for(int k = 0; k < token.size(); k += 2) {
            const int hi = hexDigitValue(token.at(k));
            if(hi < 0) {
                if(outError) {
                    *outError = QCoreApplication::translate("WoCommandDispatch", "Invalid hex character '%1'").arg(token.at(k));
                }
                return false;
            }
            const int lo = hexDigitValue(token.at(k + 1));
            if(lo < 0) {
                if(outError) {
                    *outError = QCoreApplication::translate("WoCommandDispatch", "Invalid hex character '%1'").arg(token.at(k + 1));
                }
                return false;
            }
            result.append(static_cast<char>((hi << 4) | lo));
        }
    }
    if(result.isEmpty()) {
        if(outError) {
            *outError = QCoreApplication::translate("WoCommandDispatch", "Empty hex payload");
        }
        return false;
    }
    if(outBytes) {
        *outBytes = result;
    }
    return true;
}

inline QString unescapeCommandText(const QString &input)
{
    QString out;
    out.reserve(input.size());
    const int n = input.size();
    for(int i = 0; i < n; ++i) {
        const QChar c = input.at(i);
        if(c == QLatin1Char('\\') && i + 1 < n) {
            const QChar next = input.at(i + 1);
            if(next == QLatin1Char('r')) {
                out.append(QLatin1Char('\r'));
                ++i;
                continue;
            }
            if(next == QLatin1Char('n')) {
                out.append(QLatin1Char('\n'));
                ++i;
                continue;
            }
            if(next == QLatin1Char('t')) {
                out.append(QLatin1Char('\t'));
                ++i;
                continue;
            }
            if(next == QLatin1Char('e')) {
                out.append(QChar(0x1B));
                ++i;
                continue;
            }
            if(next == QLatin1Char('\\')) {
                out.append(QLatin1Char('\\'));
                ++i;
                continue;
            }
            if((next == QLatin1Char('x') || next == QLatin1Char('X')) && i + 3 < n) {
                const int hi = hexDigitValue(input.at(i + 2));
                const int lo = hexDigitValue(input.at(i + 3));
                // Only 7-bit ASCII: higher values would be re-encoded by the terminal codec
                // (e.g. UTF-8 C2 AA) instead of being sent as a raw byte; use Hex mode for that.
                if(hi >= 0 && hi <= 7 && lo >= 0) {
                    out.append(QChar((hi << 4) | lo));
                    i += 3;
                    continue;
                }
            }
        }
        out.append(c);
    }
    return out;
}

inline QString lineEndingString(const QString &mode)
{
    if(mode == QLatin1String("lf")) {
        return QStringLiteral("\n");
    }
    if(mode == QLatin1String("crlf")) {
        return QStringLiteral("\r\n");
    }
    return QStringLiteral("\r");
}

inline QStringList prepareCommandChunks(const QString &rawText,
                                        bool appendEnter,
                                        const QString &lineEndingMode,
                                        bool parseEscapes,
                                        bool splitByLine)
{
    if(rawText.isEmpty()) {
        return QStringList();
    }
    QString normalized = rawText;
    normalized.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    normalized.replace(QLatin1Char('\r'), QLatin1Char('\n'));

    const QString eol = lineEndingString(lineEndingMode);
    QStringList lines = normalized.split(QLatin1Char('\n'));
    if(appendEnter && lines.size() > 1 && lines.last().isEmpty()) {
        lines.removeLast();
    }

    if(splitByLine && lines.size() > 1) {
        QStringList chunks;
        chunks.reserve(lines.size());
        for(int i = 0; i < lines.size(); ++i) {
            QString piece = parseEscapes ? unescapeCommandText(lines.at(i)) : lines.at(i);
            const bool isLast = (i == lines.size() - 1);
            if(!isLast || appendEnter) {
                if(!piece.endsWith(eol)) {
                    piece.append(eol);
                }
            }
            if(!piece.isEmpty()) {
                chunks.append(piece);
            }
        }
        return chunks;
    }

    QString combined;
    for(int i = 0; i < lines.size(); ++i) {
        if(i > 0) {
            combined.append(eol);
        }
        combined.append(parseEscapes ? unescapeCommandText(lines.at(i)) : lines.at(i));
    }
    if(appendEnter && !combined.endsWith(eol)) {
        combined.append(eol);
    }
    if(combined.isEmpty()) {
        return QStringList();
    }
    return QStringList() << combined;
}

// Resolves the single active pane inside a tab without falling back blindly to terms.first()
// when a multi-pane tab has ambiguous focus (e.g., global focus moved to a floating terminal).
template <typename TermPtrList, typename TermT>
inline TermT *resolveSinglePaneTarget(const TermPtrList &tabPanes,
                                      TermT *tabLastFocus,
                                      TermT *globalLastFocus)
{
    int validCount = 0;
    TermT *onlyPane = nullptr;
    bool tabLastInTab = false;
    bool globalLastInTab = false;
    for(int i = 0; i < tabPanes.size(); ++i) {
        TermT *p = tabPanes.at(i);
        if(p == nullptr) {
            continue;
        }
        ++validCount;
        onlyPane = p;
        if(tabLastFocus != nullptr && p == tabLastFocus) {
            tabLastInTab = true;
        }
        if(globalLastFocus != nullptr && p == globalLastFocus) {
            globalLastInTab = true;
        }
    }
    if(validCount == 0) {
        return nullptr;
    }
    if(validCount == 1) {
        return onlyPane;
    }
    if(tabLastInTab) {
        return tabLastFocus;
    }
    if(globalLastInTab) {
        return globalLastFocus;
    }
    return nullptr;
}

// A poll or a rebuilt peer list must not invalidate a locked send sequence.
struct SerialEndpointState {
    bool connected = false;
    QString key;

    bool update(bool nextConnected, const QString &nextKey)
    {
        if(connected == nextConnected && key == nextKey) {
            return false;
        }
        connected = nextConnected;
        key = nextKey;
        return true;
    }
};

template <typename TermPtr>
struct LockedTarget {
    TermPtr target;
    quint64 generation;
    LockedTarget() : generation(0) {}
    LockedTarget(const TermPtr &t, quint64 gen) : target(t), generation(gen) {}
};

// Filters a target list to only currently ready targets when locking targets for a
// multi-line or timed broadcast, recording each target's connectionGeneration so
// unready terminals cannot join mid-sequence and rapidly reconnected terminals are detected.
template <typename TermPtrList, typename ReadyPred, typename GenFn>
inline QList<LockedTarget<typename TermPtrList::value_type>> filterReadyTargetsForLock(
    const TermPtrList &candidates, ReadyPred isReady, GenFn getGeneration)
{
    typedef typename TermPtrList::value_type PtrT;
    QList<LockedTarget<PtrT>> ready;
    ready.reserve(candidates.size());
    for(int i = 0; i < candidates.size(); ++i) {
        const PtrT &ptr = candidates.at(i);
        if(ptr && isReady(ptr)) {
            ready.append(LockedTarget<PtrT>(ptr, getGeneration(ptr)));
        }
    }
    return ready;
}

// Dispatches a single chunk to locked targets, permanently evicting any target that is
// closed, disconnected, read-only, has changed connectionGeneration (rapid disconnect + reconnect),
// or fails to encode so a new or reconnected session never receives partial remaining lines.
template <typename PtrT, typename ReadyPred, typename GenFn, typename SendFn>
inline void dispatchLockedSequenceChunk(QList<LockedTarget<PtrT>> &lockedTargets,
                                        ReadyPred isReady,
                                        GenFn getGeneration,
                                        SendFn trySend,
                                        int *outSentCount,
                                        int *outSkippedCount)
{
    int sent = 0;
    int skipped = 0;
    QList<LockedTarget<PtrT>> surviving;
    surviving.reserve(lockedTargets.size());
    for(int i = 0; i < lockedTargets.size(); ++i) {
        const LockedTarget<PtrT> &entry = lockedTargets.at(i);
        if(!entry.target || !isReady(entry.target)
           || getGeneration(entry.target) != entry.generation
           || !trySend(entry.target)) {
            ++skipped;
            continue;
        }
        ++sent;
        surviving.append(entry);
    }
    lockedTargets = surviving;
    if(outSentCount) {
        *outSentCount = sent;
    }
    if(outSkippedCount) {
        *outSkippedCount = skipped;
    }
}

inline QVariantMap defaultRdpSettings()
{
    QVariantMap defaults;
    defaults.insert(QStringLiteral("desktopType"), QStringLiteral("desktop"));
    defaults.insert(QStringLiteral("colorDepth"), 32);
    defaults.insert(QStringLiteral("audioMode"), 0);
    defaults.insert(QStringLiteral("noContent"), false);
    defaults.insert(QStringLiteral("noWallpaper"), false);
    defaults.insert(QStringLiteral("noTheme"), false);
    defaults.insert(QStringLiteral("noFontSmooth"), false);
    defaults.insert(QStringLiteral("noSmartResize"), false);
    defaults.insert(QStringLiteral("autoReconnect"), false);
    return defaults;
}

} // namespace WoCommandDispatch
