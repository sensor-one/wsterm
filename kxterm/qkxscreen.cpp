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

#include "qkxscreen.h"
#include "qkxhistory.h"

#include <QDebug>
#include <QtGlobal>

QKxScreen::QKxScreen(QObject *parent)
    : QObject(parent)
    , m_rows(40)
    , m_columns(80)
    , m_cursorVisible(false)
    , m_screenReverse(false)
    , m_icapture(1)
    , m_nextLogicalLineId(1)
{
}

QKxScreen::~QKxScreen()
{
    m_selection.clear();
}

QKxHistory *QKxScreen::history()
{
    return m_history;
}

void QKxScreen::setHistory(QKxHistory *p)
{
    m_history = p;
}

void QKxScreen::setHistoryFile(const QString &file)
{
    if(m_historyFile != nullptr) {
        delete m_historyFile;
    }
    m_historyFile = new QKxHistoryFile(file, this);
}

void QKxScreen::stopHistoryFile()
{
    if(m_historyFile != nullptr) {
        delete m_historyFile;
    }
}

void QKxScreen::cleanHistory()
{
    m_history->clear();
}

bool QKxScreen::hasHistoryFile() const
{
    return m_historyFile != nullptr;
}

void QKxScreen::clearAll()
{
    m_history->clear();
    m_image.clear();
    clearSelection();
    m_cursorNow.reset();
    m_cursorSave.reset();
}

void QKxScreen::clearScreen()
{
    while(!m_image.isEmpty()){
        const TermLine& line = m_image.takeFirst();
        m_history->append(line);
        outputToHistoryFile(line);
    }
    clearSelection();
    m_cursorNow.reset();
    m_cursorSave.reset();
}

void QKxScreen::resize(int row, int column)
{
    if(row < 1) {
        row = 1;
    }
    if(column < 1) {
        column = 1;
    }
    if(m_rows == row && m_columns == column) {
        return;
    }

    // Alternate screen (no scrollback history, e.g. vim/htop/tmux): do not reflow.
    if(m_history == nullptr || m_history->maxLine() <= 0) {
        if(m_image.length() > row) {
            m_image.resize(row);
        }
        m_rows = row;
        m_columns = column;
        m_tabs.resize(column);
        m_cursorNow.x = qBound(0, m_cursorNow.x, column - 1);
        m_cursorNow.y = qBound(0, m_cursorNow.y, row - 1);
        m_cursorNow.cs = TermCursor::CS_Normal;
        m_cursorSave.x = qBound(0, m_cursorSave.x, column - 1);
        m_cursorSave.y = qBound(0, m_cursorSave.y, row - 1);
        return;
    }

    auto isBlankCell = [](const TermChar &tc) -> bool {
        return tc.c == 32 && tc.extra.isEmpty() && tc.count == 1 && !tc.graphic
               && tc.attr.flags == 0 && tc.attr.fg.isDefault() && tc.attr.bg.isDefault();
    };
    auto hasVisibleContent = [&](const TermLine &line) -> bool {
        for(int i = 0; i < line.cs.length(); ++i) {
            const TermChar &tc = line.cs.at(i);
            if(tc.count == 0) {
                continue;
            }
            if(!isBlankCell(tc)) {
                return true;
            }
        }
        return false;
    };

    // Height-only resize: push/pull lines between m_image and m_history without reflow.
    if(column == m_columns) {
        int imgCount = m_image.length();
        int minKeep = qBound(0, m_cursorNow.y + 1, imgCount);
        while(imgCount > minKeep && !hasVisibleContent(m_image.at(imgCount - 1))) {
            imgCount--;
        }
        if(imgCount < m_image.length()) {
            m_image.resize(imgCount);
        }

        int n = m_image.length() - row;
        if(n > 0) {
            clearSelection();
            for(int i = 0; i < n; ++i) {
                if(!m_image.isEmpty()) {
                    TermLine line = m_image.takeFirst();
                    m_history->append(line);
                }
            }
            m_cursorNow.y -= n;
            m_cursorSave.y -= n;
        }else if(n < 0 && row > m_rows && m_history->lineCount() > 0) {
            clearSelection();
            int pull = qMin(qMin(-n, row - m_rows), m_history->lineCount());
            for(int i = 0; i < pull; ++i) {
                TermLine line = m_history->takeLast();
                m_image.insert(0, line);
            }
            m_cursorNow.y += pull;
            m_cursorSave.y += pull;
        }

        m_rows = row;
        m_columns = column;
        m_tabs.resize(column);
        m_cursorNow.y = qBound(0, m_cursorNow.y, row - 1);
        m_cursorSave.y = qBound(0, m_cursorSave.y, row - 1);
        return;
    }

    // Width changed on normal screen: reflow history + viewport lines to new column width.
    clearSelection();
    clearCapture();

    const int histCount = m_history->lineCount();
    int imgCount = m_image.length();
    int minKeep = qBound(0, qMax(m_cursorNow.y, m_cursorSave.y) + 1, imgCount);
    while(imgCount > minKeep && !hasVisibleContent(m_image.at(imgCount - 1))) {
        imgCount--;
    }

    QVector<TermLine> allLines;
    allLines.reserve(histCount + qMax(imgCount, qMax(m_cursorNow.y, m_cursorSave.y) + 1));
    for(int i = 0; i < histCount; ++i) {
        allLines.append(m_history->lineAt(i));
    }
    for(int i = 0; i < imgCount; ++i) {
        allLines.append(m_image.at(i));
    }

    const int curAbsY = histCount + qMax(0, m_cursorNow.y);
    const int curX = qMax(0, m_cursorNow.x);
    const bool curWrapNext = (m_cursorNow.cs == TermCursor::CS_WrapNext);
    const int saveAbsY = histCount + qMax(0, m_cursorSave.y);
    const int saveX = qMax(0, m_cursorSave.x);
    const bool saveWrapNext = (m_cursorSave.cs == TermCursor::CS_WrapNext);

    const int maxCursorAbsY = qMax(curAbsY, saveAbsY);
    if(!allLines.isEmpty() || maxCursorAbsY > 0) {
        while(allLines.size() <= maxCursorAbsY) {
            allLines.append(TermLine());
        }
    }

    if(allLines.isEmpty()) {
        m_rows = row;
        m_columns = column;
        m_tabs.resize(column);
        m_cursorNow.x = qBound(0, m_cursorNow.x, column - 1);
        m_cursorNow.y = qBound(0, m_cursorNow.y, row - 1);
        m_cursorNow.cs = TermCursor::CS_Normal;
        m_cursorSave.x = qBound(0, m_cursorSave.x, column - 1);
        m_cursorSave.y = qBound(0, m_cursorSave.y, row - 1);
        m_cursorSave.cs = TermCursor::CS_Normal;
        return;
    }

    QVector<TermLine> reflowed;
    reflowed.reserve(allLines.size());

    int newCurAbsY = 0;
    int newCurX = 0;
    bool newCurWrapNext = false;
    bool curMapped = false;

    int newSaveAbsY = 0;
    int newSaveX = 0;
    bool newSaveWrapNext = false;
    bool saveMapped = false;

    const int totalInput = allLines.size();
    int p = 0;
    while(p < totalInput) {
        const TermTextSize lineType = allLines.at(p).t;
        // Reflow must not turn a never-written blank row into a newly written line.
        const qint64 origLogicalId = allLines.at(p).logicalId;
        int end = p;
        while(end + 1 < totalInput) {
            const TermLine &nextLine = allLines.at(end + 1);
            if(!nextLine.cs.isEmpty() && nextLine.cs.at(0).wrap && nextLine.t == lineType) {
                end++;
            }else{
                break;
            }
        }

        // Assemble logical line from physical segments [p .. end].
        QVector<TermChar> logical;
        int curLogicalIdx = -1;
        int saveLogicalIdx = -1;
        for(int q = p; q <= end; ++q) {
            const TermLine &pl = allLines.at(q);
            const int baseOffset = logical.size();
            const int plen = pl.cs.length();

            if(q == curAbsY) {
                int effX = curWrapNext ? qMax(plen, curX + 1) : curX;
                curLogicalIdx = baseOffset + effX;
            }
            if(q == saveAbsY) {
                int effSaveX = saveWrapNext ? qMax(plen, saveX + 1) : saveX;
                saveLogicalIdx = baseOffset + effSaveX;
            }

            for(int i = 0; i < plen; ++i) {
                TermChar tc = pl.cs.at(i);
                tc.wrap = false;
                if(tc.count == 2) {
                    if(i + 1 < plen && pl.cs.at(i + 1).count == 0) {
                        TermChar pad = pl.cs.at(i + 1);
                        pad.wrap = false;
                        logical.append(tc);
                        logical.append(pad);
                        i++;
                    }else{
                        // Guard against malformed trailing wide cell without placeholder
                        TermChar pad;
                        pad.c = 0;
                        pad.count = 0;
                        pad.wrap = false;
                        pad.attr.reset();
                        logical.append(tc);
                        logical.append(pad);
                    }
                }else if(tc.count == 0) {
                    // Orphan placeholder cell; skip
                    continue;
                }else{
                    logical.append(tc);
                }
            }
        }

        // Trim trailing default empty cells (preserving cells up to cursor offset).
        int minLen = 0;
        if(curLogicalIdx >= 0) {
            minLen = qMax(minLen, qMin(curLogicalIdx, logical.size()));
        }
        if(saveLogicalIdx >= 0) {
            minLen = qMax(minLen, qMin(saveLogicalIdx, logical.size()));
        }
        int trimmedLen = logical.size();
        while(trimmedLen > minLen) {
            const TermChar &last = logical.at(trimmedLen - 1);
            if(last.count == 0) {
                break;
            }
            if(isBlankCell(last)) {
                trimmedLen--;
            }else{
                break;
            }
        }
        logical.resize(trimmedLen);

        const int N = logical.size();
        if(N == 0) {
            TermLine emptyLine;
            emptyLine.t = lineType;
            emptyLine.logicalId = origLogicalId;
            int chunkAbsY = reflowed.size();
            reflowed.append(emptyLine);
            if(curLogicalIdx >= 0) {
                newCurAbsY = chunkAbsY;
                newCurX = qBound(0, curLogicalIdx, column - 1);
                newCurWrapNext = false;
                curMapped = true;
            }
            if(saveLogicalIdx >= 0) {
                newSaveAbsY = chunkAbsY;
                newSaveX = qBound(0, saveLogicalIdx, column - 1);
                newSaveWrapNext = false;
                saveMapped = true;
            }
        }else{
            int idx = 0;
            while(idx < N) {
                TermLine chunk;
                chunk.t = lineType;
                chunk.logicalId = origLogicalId;
                const bool isContinuation = (idx > 0);
                const int chunkStart = idx;

                while(idx < N) {
                    int step = 1;
                    if(logical.at(idx).count == 2 && idx + 1 < N && logical.at(idx + 1).count == 0) {
                        step = 2;
                    }
                    if(!chunk.cs.isEmpty() && chunk.cs.size() + step > column) {
                        break;
                    }
                    chunk.cs.append(logical.at(idx));
                    if(step == 2) {
                        chunk.cs.append(logical.at(idx + 1));
                    }
                    idx += step;
                }

                if(isContinuation && !chunk.cs.isEmpty()) {
                    chunk.cs[0].wrap = true;
                }

                const int chunkEnd = idx;
                const int chunkAbsY = reflowed.size();
                reflowed.append(chunk);

                if(curLogicalIdx >= chunkStart && curLogicalIdx < chunkEnd) {
                    newCurAbsY = chunkAbsY;
                    newCurX = curLogicalIdx - chunkStart;
                    newCurWrapNext = false;
                    curMapped = true;
                }
                if(saveLogicalIdx >= chunkStart && saveLogicalIdx < chunkEnd) {
                    newSaveAbsY = chunkAbsY;
                    newSaveX = saveLogicalIdx - chunkStart;
                    newSaveWrapNext = false;
                    saveMapped = true;
                }
            }

            // Handle cursor at or past the end of the logical line.
            const TermLine &lastChunk = reflowed.last();
            const int lastChunkAbsY = reflowed.size() - 1;
            const int lastLen = lastChunk.cs.size();

            if(curLogicalIdx >= N) {
                int posInLast = lastLen + (curLogicalIdx - N);
                if(posInLast < column) {
                    newCurAbsY = lastChunkAbsY;
                    newCurX = posInLast;
                    newCurWrapNext = false;
                }else if(posInLast == column) {
                    newCurAbsY = lastChunkAbsY;
                    newCurX = (lastLen >= 2 && lastChunk.cs.at(lastLen - 1).count == 0) ? (lastLen - 2) : (column - 1);
                    newCurWrapNext = true;
                }else{
                    newCurAbsY = lastChunkAbsY;
                    newCurX = column - 1;
                    newCurWrapNext = false;
                }
                curMapped = true;
            }
            if(saveLogicalIdx >= N) {
                int posInLast = lastLen + (saveLogicalIdx - N);
                if(posInLast < column) {
                    newSaveAbsY = lastChunkAbsY;
                    newSaveX = posInLast;
                    newSaveWrapNext = false;
                }else if(posInLast == column) {
                    newSaveAbsY = lastChunkAbsY;
                    newSaveX = (lastLen >= 2 && lastChunk.cs.at(lastLen - 1).count == 0) ? (lastLen - 2) : (column - 1);
                    newSaveWrapNext = true;
                }else{
                    newSaveAbsY = lastChunkAbsY;
                    newSaveX = column - 1;
                    newSaveWrapNext = false;
                }
                saveMapped = true;
            }
        }

        p = end + 1;
    }

    const int totalReflowed = reflowed.size();
    if(totalReflowed <= row) {
        m_history->clear();
        m_image = reflowed;
        m_cursorNow.y = curMapped ? qBound(0, newCurAbsY, row - 1) : qBound(0, m_cursorNow.y, row - 1);
        m_cursorSave.y = saveMapped ? qBound(0, newSaveAbsY, row - 1) : qBound(0, m_cursorSave.y, row - 1);
    }else{
        const int split = totalReflowed - row;
        const int maxHist = m_history->maxLine();
        const int histStart = (maxHist > 0 && split > maxHist) ? (split - maxHist) : 0;
        QList<TermLine> newHistory;
        newHistory.reserve(split - histStart);
        for(int i = histStart; i < split; ++i) {
            newHistory.append(reflowed.at(i));
        }
        m_history->setLines(newHistory);
        m_image = reflowed.mid(split);
        m_cursorNow.y = curMapped ? qBound(0, newCurAbsY - split, row - 1) : qBound(0, m_cursorNow.y, row - 1);
        m_cursorSave.y = saveMapped ? qBound(0, newSaveAbsY - split, row - 1) : qBound(0, m_cursorSave.y, row - 1);
    }

    m_rows = row;
    m_columns = column;
    m_tabs.resize(column);
    m_cursorNow.x = curMapped ? qBound(0, newCurX, column - 1) : qBound(0, m_cursorNow.x, column - 1);
    m_cursorNow.cs = (curMapped && newCurWrapNext) ? TermCursor::CS_WrapNext : TermCursor::CS_Normal;
    m_cursorSave.x = saveMapped ? qBound(0, newSaveX, column - 1) : qBound(0, m_cursorSave.x, column - 1);
    m_cursorSave.cs = (saveMapped && newSaveWrapNext) ? TermCursor::CS_WrapNext : TermCursor::CS_Normal;
}

TermLine QKxScreen::lineAt(int y) const
{
    if(y < 0) {
        return TermLine();
    }
    if(m_history->lineCount() > y) {
        return m_history->lineAt(y);
    }
    y -= m_history->lineCount();
    if(y >= m_image.length() || y < 0) {
        return TermLine();
    }
    return m_image.at(y);
}

TermCursor QKxScreen::cursor() const
{
    return m_cursorNow;
}

bool QKxScreen::visibleCursor() const
{
    return m_cursorVisible;
}

bool QKxScreen::screenReverse() const
{
    return m_screenReverse;
}

void QKxScreen::clearSelection()
{
    m_selection.clear();
}

QMap<QPoint, QPoint> QKxScreen::selectionToView() const
{
    return m_selection;
}

void QKxScreen::setSelectionToView(const QPoint &start, const QPoint &end)
{
    m_selection.clear();
    if(qMapLessThanKey(start, end)) {
        m_selection.insert(start, end);
    }else{
        m_selection.insert(end, start);
    }
}

void QKxScreen::setSelectionToView(const QMap<QPoint, QPoint> &find)
{
    m_selection = find;
}

void QKxScreen::setCursorPosition(int r, int c)
{
    m_cursorNow.x = c;
    m_cursorNow.y = r;
}

void QKxScreen::clearCapture()
{
    m_capture.clear();
}

int QKxScreen::setCapture(const QPoint &pt)
{
    int id = m_icapture++;
    m_capture.insert(id, pt);
    return id;
}

bool QKxScreen::releaseCapture(int id, QPoint *pt)
{
    if(m_capture.contains(id)) {
        QPoint tmp = m_capture.take(id);
        if(pt) {
            *pt = tmp;
        }
        return true;
    }
    return false;
}

void QKxScreen::resetColor(int c)
{
    //qDebug() << "resetColor(c:" << c << ")";
}

void QKxScreen::defineColor(int c, const wchar_t *s)
{
    //qDebug() << "define_color(c:" << c << ",s:"<< s << ")";
}

void QKxScreen::defineCharset(int n, TermCharset cs)
{
    //qDebug() << "define_charset(n:" << n << ",cs:" << cs << ")";
}

void QKxScreen::selectCharset(int n)
{
    //qDebug() << "select_charset(n:" << n << ")";
}

void QKxScreen::showCursor(const TermCursor &tc)
{
    //qDebug() << "showCursor: Screen" << quint64(this) << "maxLine" << history()->maxLine();
    m_cursorVisible = true;
    updateCursor(tc);
}

void QKxScreen::hideCursor(const TermCursor &tc)
{
    //qDebug() << "hideCursor: Screen" << quint64(this) << "maxLine" << history()->maxLine();
    m_cursorVisible = false;
    updateCursor(tc);
}

void QKxScreen::clearTabs()
{
    m_tabs.resize(m_columns);
    m_tabs.fill(false, m_columns);
}

void QKxScreen::setTab(int x)
{
    m_tabs.setBit(x, true);
}

void QKxScreen::resetTab(int x)
{
    m_tabs.setBit(x, false);
}

int QKxScreen::getNextTab(int x, int n)
{
    if( n > 0) {
        n = n == 0 ? 1 : n;
        while(n > 0 && x < m_columns - 1) {
            x += 1;
            while((x < m_columns - 1) && !m_tabs.testBit(x)) {
                x++;
            }
            n--;
        }
        return x;
    }
    n = n == 0 ? 1 : -n;
    while((n > 0) && (x > 0)) {
        x--;
        while((x > 0) && !m_tabs[x]) {
            x--;
        }
        n--;
    }
    return x;
}

void QKxScreen::putReversedQuestionMark(const TermCursor &tc)
{
    Q_UNUSED(tc)
    //qDebug() << "putReversedQuestionMark(n:";
}

void QKxScreen::putChar(wchar_t c, int char_width, const TermCursor &tc)
{
    if(tc.y < 0 || tc.x < 0) {
        return;
    }
    if(m_image.length() <= tc.y) {
        m_image.resize(tc.y+1);
    }
    TermLine &line = m_image[tc.y];
    if(line.logicalId == 0) {
        line.logicalId = m_nextLogicalLineId++;
    }
    if(line.cs.length() < (tc.x + char_width)) {
        line.cs.resize(tc.x+char_width);
    }
    TermChar tmp;
    tmp.c = c;
    tmp.wrap = tc.cs == TermCursor::CS_WrapNext;
    tmp.count = char_width;
    tmp.attr = tc.attrs;
    tmp.graphic = tc.graphicCharset();
    line.cs[tc.x] = tmp;
    if(char_width > 1) {
        tmp.c = 0;
        tmp.count = 0;
        tmp.attr.reset();
        line.cs[tc.x+1] = tmp;
    }
}

void QKxScreen::putGlyph(int row, int col, char32_t c, const QString &extra, int width,
                         const TermAttributes &attr, bool continuation, TermTextSize textSize)
{
    if(row < 0 || col < 0 || row >= m_rows || col >= m_columns) {
        return;
    }
    if(width < 1) {
        width = 1;
    }else if(width > 2) {
        width = 2;
    }
    if(col + width > m_columns) {
        width = m_columns - col;
    }
    if(m_image.length() <= row) {
        m_image.resize(row + 1);
    }
    TermLine &line = m_image[row];
    if(line.logicalId == 0) {
        line.logicalId = m_nextLogicalLineId++;
    }
    line.t = textSize;
    if(line.cs.length() < col + width) {
        line.cs.resize(col + width);
    }

    // If overwriting the trailing placeholder of a previous wide character, blank its leading cell.
    if(col > 0 && line.cs.at(col).count == 0) {
        TermChar &lead = line.cs[col - 1];
        bool keepWrap = (col - 1 == 0) ? lead.wrap : false;
        lead.reset();
        lead.wrap = keepWrap;
    }
    // If overwriting the leading cell of an existing wide character with a narrower glyph, clear its trailing cell.
    if(col + width < line.cs.length() && line.cs.at(col + width).count == 0) {
        line.cs[col + width].reset();
    }

    bool firstColWrap = (col == 0) ? continuation : false;
    TermChar tmp;
    tmp.c = c;
    tmp.extra = extra;
    tmp.wrap = firstColWrap;
    tmp.count = width;
    tmp.attr = attr;
    tmp.graphic = false;
    line.cs[col] = tmp;
    if(width == 2 && col + 1 < line.cs.length()) {
        TermChar pad;
        pad.c = 0;
        pad.extra.clear();
        pad.wrap = false;
        pad.count = 0;
        pad.attr.reset();
        pad.graphic = false;
        line.cs[col + 1] = pad;
    }
    if(!line.cs.isEmpty()) {
        line.cs[0].wrap = continuation;
    }
}

void QKxScreen::eraseRect(int startRow, int endRow, int startCol, int endCol, const TermAttributes &attr)
{
    startRow = qBound(0, startRow, m_rows);
    endRow = qBound(0, endRow, m_rows);
    startCol = qBound(0, startCol, m_columns);
    endCol = qBound(0, endCol, m_columns);
    if(startRow >= endRow || startCol >= endCol) {
        return;
    }
    const bool defaultAttrs = (attr.flags == 0 && attr.fg.isDefault() && attr.bg.isDefault());
    if(!defaultAttrs && m_image.length() < endRow) {
        m_image.resize(endRow);
    }
    for(int y = startRow; y < endRow; ++y) {
        if(y >= m_image.length()) {
            if(defaultAttrs) {
                continue;
            }
            m_image.resize(y + 1);
        }
        TermLine &line = m_image[y];
        if(startCol <= 0 && endCol >= m_columns) {
            line.logicalId = 0;
        }
        if(defaultAttrs && endCol >= m_columns) {
            if(startCol <= 0) {
                line.cs.clear();
            }else if(line.cs.length() > startCol) {
                if(line.cs.at(startCol).count == 0 && startCol > 0) {
                    bool keepWrap = (startCol - 1 == 0) ? line.cs.at(0).wrap : false;
                    line.cs[startCol - 1].reset();
                    line.cs[startCol - 1].wrap = keepWrap;
                }
                line.cs.resize(startCol);
            }
            continue;
        }
        if(line.cs.length() < endCol) {
            if(defaultAttrs && startCol >= line.cs.length()) {
                continue;
            }
            line.cs.resize(endCol);
        }
        if(startCol > 0 && startCol < line.cs.length() && line.cs.at(startCol).count == 0) {
            bool keepWrap = (startCol - 1 == 0) ? line.cs.at(0).wrap : false;
            line.cs[startCol - 1].reset();
            line.cs[startCol - 1].wrap = keepWrap;
        }
        if(endCol < line.cs.length() && line.cs.at(endCol).count == 0) {
            line.cs[endCol].reset();
        }
        for(int x = startCol; x < endCol; ++x) {
            line.cs[x].reset();
            line.cs[x].attr = attr;
        }
    }
}

void QKxScreen::moveRect(int destStartRow, int destEndRow, int destStartCol, int destEndCol,
                         int srcStartRow, int srcStartCol)
{
    int height = destEndRow - destStartRow;
    int width = destEndCol - destStartCol;
    if(height <= 0 || width <= 0) {
        return;
    }
    int maxRow = qMax(destEndRow, srcStartRow + height);
    if(maxRow > m_rows) {
        maxRow = m_rows;
    }
    if(m_image.length() < maxRow) {
        m_image.resize(maxRow);
    }

    int rowStart = (destStartRow <= srcStartRow) ? 0 : height - 1;
    int rowStep  = (destStartRow <= srcStartRow) ? 1 : -1;
    int colStart = (destStartCol <= srcStartCol) ? 0 : width - 1;
    int colStep  = (destStartCol <= srcStartCol) ? 1 : -1;

    for(int r = 0; r < height; ++r) {
        int dr = destStartRow + rowStart + r * rowStep;
        int sr = srcStartRow + rowStart + r * rowStep;
        if(dr < 0 || dr >= m_rows || sr < 0 || sr >= m_rows) {
            continue;
        }
        if(destStartCol == 0 && srcStartCol == 0 && width >= m_columns) {
            m_image[dr] = m_image.at(sr);
            continue;
        }
        // Snapshot source row when moving within the same row to avoid aliasing during resize/write.
        const TermLine srcCopy = (dr == sr) ? m_image.at(sr) : TermLine();
        const TermLine &srcLine = (dr == sr) ? srcCopy : m_image.at(sr);
        TermLine &dstLine = m_image[dr];
        if(dstLine.cs.length() < destEndCol) {
            dstLine.cs.resize(destEndCol);
        }
        // Clean up any wide character split at the left/right edges of the destination range.
        if(destStartCol > 0 && destStartCol < dstLine.cs.length() && dstLine.cs.at(destStartCol).count == 0) {
            bool keepWrap = (destStartCol - 1 == 0) ? dstLine.cs.at(0).wrap : false;
            dstLine.cs[destStartCol - 1].reset();
            dstLine.cs[destStartCol - 1].wrap = keepWrap;
        }
        if(destEndCol < dstLine.cs.length() && dstLine.cs.at(destEndCol).count == 0) {
            dstLine.cs[destEndCol].reset();
        }
        for(int c = 0; c < width; ++c) {
            int dc = destStartCol + colStart + c * colStep;
            int sc = srcStartCol + colStart + c * colStep;
            if(dc < 0 || dc >= m_columns) {
                continue;
            }
            if(sc >= 0 && sc < srcLine.cs.length()) {
                dstLine.cs[dc] = srcLine.cs.at(sc);
                if(dc != 0) {
                    dstLine.cs[dc].wrap = false;
                }
            }else{
                dstLine.cs[dc].reset();
            }
        }
        // Guard against orphan wide-char halves introduced at the destination boundaries.
        if(destStartCol < dstLine.cs.length() && dstLine.cs.at(destStartCol).count == 0) {
            dstLine.cs[destStartCol].reset();
        }
        if(destEndCol > 0 && destEndCol - 1 < dstLine.cs.length() && dstLine.cs.at(destEndCol - 1).count == 2) {
            bool keepWrap = (destEndCol - 1 == 0) ? dstLine.cs.at(0).wrap : false;
            dstLine.cs[destEndCol - 1].reset();
            dstLine.cs[destEndCol - 1].wrap = keepWrap;
        }
    }
}

void QKxScreen::setLineInfo(int row, bool continuation, TermTextSize textSize)
{
    if(row < 0 || row >= m_rows) {
        return;
    }
    if(m_image.length() <= row) {
        if(!continuation && textSize == TS_Normal) {
            return;
        }
        m_image.resize(row + 1);
    }
    m_image[row].t = textSize;
    if(!m_image[row].cs.isEmpty()) {
        m_image[row].cs[0].wrap = continuation;
    }
}

void QKxScreen::clearRegion(int x1, int y1, int x2, int y2, const TermCursor &tc)
{
    if(m_image.length() <= y2) {
        m_image.resize(y2+1);
    }
    const bool defaultAttrs = (tc.attrs.flags == 0 && tc.attrs.fg.isDefault() && tc.attrs.bg.isDefault());
    for(int y = y1; y <= y2; y++) {
        TermLine &line = m_image[y];
        if(x1 <= 0 && x2 >= m_columns - 1) {
            line.logicalId = 0;
        }
        if(defaultAttrs && x2 >= m_columns - 1) {
            if(x1 <= 0) {
                line.cs.clear();
            }else if(line.cs.length() > x1) {
                line.cs.resize(x1);
            }
            continue;
        }
        if(line.cs.length() <= x2) {
            line.cs.resize(x2+1);
        }
        for(int x = x1; x <= x2; x++) {
            line.cs[x].reset();
            line.cs[x].attr = tc.attrs;
        }
    }
}

void QKxScreen::insertChars(int x, int n, const TermCursor &tc)
{
    if(m_image.length() <= tc.y) {
        m_image.resize(tc.y);
    }
    TermLine& line = m_image[tc.y];
    if(line.cs.length() <= x) {
        line.cs.resize(x+1);
    }
    TermChar tmp;
    for(int i = 0; i < n; i++){
        line.cs.insert(x, tmp);
    }
    if(line.cs.length() > m_columns) {
        line.cs.resize(m_columns);
    }
}

void QKxScreen::deleteChars(int x, int n, const TermCursor &tc)
{
    if(m_image.length() <= tc.y) {
        m_image.resize(tc.y);
    }
    TermLine& line = m_image[tc.y];
    if(line.cs.length() <= x) {
        line.cs.resize(x+1);
    }
    for(int i = 0; i < n; i++){
        if(line.cs.length() > x) {
            line.cs.removeAt(x);
        }
    }
}

void QKxScreen::scrollUp(int y1, int y2, int n)
{
    // full screen scroll
    if(m_image.length() <= y2) {
        m_image.resize(y2 + 1);
    }
    int cnt = 0;
    for(int i = 0; i < n; i++){
        if(m_image.length() <= y2) {
            m_image.append(TermLine());
        }else{
            m_image.insert(y2+1, TermLine());
        }
        const TermLine& line = m_image.takeAt(y1);
        cnt += m_history->append(line);
        outputToHistoryFile(line);
    }
    // fix selection    
    if(cnt > 0){
        if(!m_selection.isEmpty()) {
            QMap<QPoint, QPoint> tmp;
            for(QMap<QPoint, QPoint>::iterator it = m_selection.begin(); it != m_selection.end(); it++)
            {
                QPoint pt1 = it.key();
                pt1.setY(pt1.y() - cnt);
                QPoint pt2 = it.value();
                pt2.setY(pt2.y() - cnt);
                if(m_history->maxLine() == 0) {
                    if(pt1.y() < y1) {
                        continue;
                    }
                }
                if(pt2.y() < 0) {
                    continue;
                }
                tmp.insert(pt1, pt2);
            }
            tmp.swap(m_selection);
        }
        if(!m_capture.isEmpty()) {
            QMap<int, QPoint> tmp;
            for(QMap<int,QPoint>::iterator it = m_capture.begin(); it != m_capture.end(); it++) {
                QPoint pt = it.value();
                pt.setY(pt.y() - cnt);
                if(m_history->maxLine() == 0) {
                    if(pt.y() < y1) {
                        continue;
                    }
                }
                tmp.insert(it.key(), pt);
            }
            tmp.swap(m_capture);
        }
    }
}

void QKxScreen::scrollDown(int y1, int y2, int n)
{
    if(m_image.length() <= y2) {
        m_image.resize(y2 + 1);
    }
    if(y1 == 0 && y2 == m_rows - 1) {
        for(int i = 0; i < n; i++){
            m_image.removeLast();
            m_image.insert(0, TermLine());
        }
    }else{
        for(int i = 0; i < n; i++){
            m_image.removeAt(y2);
            m_image.insert(y1, TermLine());
        }
    }
    // fix selection
    if(m_history->maxLine() == 0) {
        if(!m_selection.isEmpty()) {
            QMap<QPoint, QPoint> tmp;
            for(QMap<QPoint, QPoint>::iterator it = m_selection.begin(); it != m_selection.end(); it++)
            {
                QPoint pt1 = it.key();
                pt1.setY(pt1.y() + n);
                QPoint pt2 = it.value();
                pt2.setY(pt2.y() + n);
                if(pt2.y() > y2) {
                    continue;
                }
                tmp.insert(pt1, pt2);
            }
            tmp.swap(m_selection);
        }
    }
}

void QKxScreen::setLineTextSize(int y, TermTextSize t)
{
    if(m_image.length() <= y) {
        m_image.resize(y+1);
    }
    m_image[y].t = t;
}

void QKxScreen::flagCursorVisible(bool state)
{
    m_cursorVisible = state;
}

void QKxScreen::flagScreenReversed(bool state)
{
    m_screenReverse = state;
}

void QKxScreen::saveCursor(const TermCursor &cursor)
{
    m_cursorSave = cursor;
}

TermCursor QKxScreen::restoreCursor() const
{
    return m_cursorSave;
}

void QKxScreen::updateCursor(const TermCursor &cursor)
{
    m_cursorNow = cursor;
}

TermCursor QKxScreen::cursorNow() const
{
    return m_cursorNow;
}

void QKxScreen::outputToHistoryFile(const TermLine &line)
{
    if(m_historyFile) {
        m_historyFile->append(line);
    }
}
