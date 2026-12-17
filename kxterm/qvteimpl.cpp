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

#include "qvteimpl.h"

#include "qkxscreen.h"
#include "qkxhistory.h"
#include "qkxcolorschema.h"

#include "vterm.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <QTextCodec>
#include <QDebug>
#include <QFont>
#include <QApplication>
#include <QClipboard>
#include <QDateTime>
#include <QTimer>
#include <QUrl>

static const int MAX_OSC_PAYLOAD_BYTES  = 64 * 1024;
static const int MAX_OSC99_TOTAL_CHARS  = 64 * 1024;
static const qint64 OSC99_PENDING_TTL_MS = 30 * 1000;
static const int MAX_CLIPBOARD_BYTES    = 4 * 1024 * 1024;
static const int MAX_TITLE_BYTES       = 4096;

static TermColor convertVTermColor(const VTermColor &col, bool isBg)
{
    TermColor tc;
    if((!isBg && VTERM_COLOR_IS_DEFAULT_FG(&col)) || (isBg && VTERM_COLOR_IS_DEFAULT_BG(&col))) {
        tc.reset();
        return tc;
    }
    if(VTERM_COLOR_IS_INDEXED(&col)) {
        tc.type = TermColor::CT_Indexed;
        tc.color = col.indexed.idx;
        return tc;
    }
    tc.type = TermColor::CT_Truecolor;
    tc.color = (1u << 24)
             | (unsigned(col.rgb.red) << 16)
             | (unsigned(col.rgb.green) << 8)
             | unsigned(col.rgb.blue);
    return tc;
}

static TermTextSize convertLineTextSize(unsigned int dwl, unsigned int dhl)
{
    if(dhl == 1) {
        return TS_TopHalf;
    }
    if(dhl == 2) {
        return TS_BottomHalf;
    }
    if(dwl) {
        return TS_DoubleWidth;
    }
    return TS_Normal;
}

struct LibVTermBridge
{
    static int onPutGlyph(VTermGlyphInfo *info, VTermPos pos, void *user)
    {
        QVteImpl *self = static_cast<QVteImpl *>(user);
        if(!self || !self->m_screen || !info) {
            return 1;
        }
        char32_t ch = (info->chars && info->chars[0]) ? char32_t(info->chars[0]) : char32_t(' ');
        QString extra;
        if(info->chars && info->chars[0]) {
            for(int i = 1; i < VTERM_MAX_CHARS_PER_CELL && info->chars[i] != 0; ++i) {
                uint cp = uint(info->chars[i]);
                if(cp <= 0xFFFF) {
                    extra.append(QChar(ushort(cp)));
                }else{
                    extra.append(QString::fromUcs4(&cp, 1));
                }
            }
        }
        bool continuation = false;
        TermTextSize textSize = convertLineTextSize(info->dwl, info->dhl);
        if(self->m_state && pos.row >= 0 && pos.row < self->m_rows) {
            const VTermLineInfo *li = vterm_state_get_lineinfo(self->m_state, pos.row);
            if(li) {
                continuation = (li->continuation != 0);
                if(textSize == TS_Normal) {
                    textSize = convertLineTextSize(li->doublewidth, li->doubleheight);
                }
            }
        }
        self->m_screen->putGlyph(pos.row, pos.col, ch, extra, info->width,
                                 self->m_penAttrs, continuation, textSize);
        self->m_flags |= QVteImpl::UF_Normal;
        return 1;
    }

    static int onMoveCursor(VTermPos pos, VTermPos oldpos, int visible, void *user)
    {
        Q_UNUSED(oldpos)
        QVteImpl *self = static_cast<QVteImpl *>(user);
        if(!self || !self->m_screen) {
            return 1;
        }
        TermCursor tc = self->m_screen->cursorNow();
        tc.x = qBound(0, pos.col, qMax(0, self->m_cols - 1));
        tc.y = qBound(0, pos.row, qMax(0, self->m_rows - 1));
        tc.cs = TermCursor::CS_Normal;
        self->m_screen->updateCursor(tc);
        self->m_screen->flagCursorVisible(visible != 0);
        self->m_flags |= QVteImpl::UF_Normal;
        return 1;
    }

    static int onScrollRect(VTermRect rect, int downward, int rightward, void *user)
    {
        QVteImpl *self = static_cast<QVteImpl *>(user);
        if(!self || !self->m_screen) {
            return 0;
        }
        // Full-screen upward scroll: push top lines into QKxHistory & history file.
        if(rightward == 0 && downward > 0
           && rect.start_col == 0 && rect.end_col == self->m_cols
           && rect.start_row == 0 && rect.end_row == self->m_rows) {
            self->m_screen->scrollUp(0, self->m_rows - 1, downward);
            // Apply current pen background color (BCE) to newly scrolled-in bottom rows if non-default.
            if(!self->m_penAttrs.bg.isDefault()) {
                TermAttributes eraseAttr;
                eraseAttr.bg = self->m_penAttrs.bg;
                int startRow = qMax(0, self->m_rows - downward);
                self->m_screen->eraseRect(startRow, self->m_rows, 0, self->m_cols, eraseAttr);
            }
            self->m_flags |= QVteImpl::UF_FullScreen;
            return 1;
        }
        // Partial regions / downward / horizontal scrolls: let libvterm decompose into moverect + erase
        // so TUI scroll regions (DECSTBM) do not pollute scrollback history and BCE works accurately.
        return 0;
    }

    static int onMoveRect(VTermRect dest, VTermRect src, void *user)
    {
        QVteImpl *self = static_cast<QVteImpl *>(user);
        if(!self || !self->m_screen) {
            return 1;
        }
        self->m_screen->moveRect(dest.start_row, dest.end_row, dest.start_col, dest.end_col,
                                 src.start_row, src.start_col);
        self->m_flags |= QVteImpl::UF_FullScreen;
        return 1;
    }

    static int onErase(VTermRect rect, int selective, void *user)
    {
        Q_UNUSED(selective)
        QVteImpl *self = static_cast<QVteImpl *>(user);
        if(!self || !self->m_screen) {
            return 1;
        }
        TermAttributes eraseAttr;
        eraseAttr.bg = self->m_penAttrs.bg;
        self->m_screen->eraseRect(rect.start_row, rect.end_row, rect.start_col, rect.end_col, eraseAttr);
        self->m_flags |= QVteImpl::UF_Normal;
        return 1;
    }

    static int onInitPen(void *user)
    {
        QVteImpl *self = static_cast<QVteImpl *>(user);
        if(self) {
            self->m_penAttrs.reset();
            self->m_kittyStackMain.clear();
            self->m_kittyStackApp.clear();
            self->m_modifyOtherKeysMain = 0;
            self->m_modifyOtherKeysApp = 0;
            self->m_osc99PendingId.clear();
            self->m_osc99PendingTitle.clear();
            self->m_osc99PendingBody.clear();
            self->m_osc99PendingStartedMs = 0;
        }
        return 1;
    }

    static int onSetPenAttr(VTermAttr attr, VTermValue *val, void *user)
    {
        QVteImpl *self = static_cast<QVteImpl *>(user);
        if(!self || !val) {
            return 1;
        }
        auto setBit = [&](unsigned int bit, bool on) {
            if(on) {
                self->m_penAttrs.flags |= bit;
            }else{
                self->m_penAttrs.flags &= ~bit;
            }
        };
        switch(attr) {
        case VTERM_ATTR_BOLD:
            setBit(TermAttributes::AF_Bold, val->boolean != 0);
            break;
        case VTERM_ATTR_DIM:
            setBit(TermAttributes::AF_HalfBright, val->boolean != 0);
            break;
        case VTERM_ATTR_UNDERLINE:
            setBit(TermAttributes::AF_Underline, val->number != 0);
            break;
        case VTERM_ATTR_ITALIC:
            setBit(TermAttributes::AF_Italic, val->boolean != 0);
            break;
        case VTERM_ATTR_BLINK:
            setBit(TermAttributes::AF_Blink, val->boolean != 0);
            break;
        case VTERM_ATTR_REVERSE:
            setBit(TermAttributes::AF_Reverse, val->boolean != 0);
            break;
        case VTERM_ATTR_CONCEAL:
            setBit(TermAttributes::AF_Invisible, val->boolean != 0);
            break;
        case VTERM_ATTR_STRIKE:
            setBit(TermAttributes::AF_Strike, val->boolean != 0);
            break;
        case VTERM_ATTR_FOREGROUND:
            self->m_penAttrs.fg = convertVTermColor(val->color, false);
            break;
        case VTERM_ATTR_BACKGROUND:
            self->m_penAttrs.bg = convertVTermColor(val->color, true);
            break;
        default:
            break;
        }
        return 1;
    }

    static int onSetTermProp(VTermProp prop, VTermValue *val, void *user)
    {
        QVteImpl *self = static_cast<QVteImpl *>(user);
        if(!self || !val) {
            return 1;
        }
        switch(prop) {
        case VTERM_PROP_ALTSCREEN: {
            bool alt = (val->boolean != 0);
            self->m_kittyStackApp.clear();
            self->m_modifyOtherKeysApp = 0;
            if(alt) {
                self->m_appScreen->clearAll();
                self->m_appScreen->resize(self->m_rows, self->m_cols);
                self->m_screen = self->m_appScreen;
            }else{
                self->m_screen = self->m_cmdScreen;
            }
            self->m_flags |= QVteImpl::UF_FullScreen;
            emit self->screenChanged();
            return 1;
        }
        case VTERM_PROP_CURSORVISIBLE:
            if(self->m_screen) {
                self->m_screen->flagCursorVisible(val->boolean != 0);
            }
            self->m_flags |= QVteImpl::UF_Normal;
            return 1;
        case VTERM_PROP_REVERSE:
            if(self->m_screen) {
                self->m_screen->flagScreenReversed(val->boolean != 0);
            }
            self->m_flags |= QVteImpl::UF_FullScreen;
            return 1;
        case VTERM_PROP_TITLE:
            if(val->string.initial) {
                self->m_titleBuf.clear();
            }
            if(val->string.str && val->string.len > 0 && self->m_titleBuf.size() < MAX_TITLE_BYTES) {
                int take = qMin(int(val->string.len), MAX_TITLE_BYTES - self->m_titleBuf.size());
                self->m_titleBuf.append(val->string.str, take);
            }
            if(val->string.final) {
                emit self->titleChanged(QString::fromUtf8(self->m_titleBuf));
                self->m_titleBuf.clear();
            }
            return 1;
        case VTERM_PROP_SYNCOUTPUT:
            if(val->boolean) {
                self->m_syncOutput = true;
                if(self->m_syncTimer) {
                    self->m_syncTimer->start(120);
                }
            }else{
                self->m_syncOutput = false;
                if(self->m_syncTimer) {
                    self->m_syncTimer->stop();
                }
                self->flushContentChanged();
            }
            return 1;
        default:
            return 1;
        }
    }

    static int onBell(void *user)
    {
        Q_UNUSED(user)
        QApplication::beep();
        return 1;
    }

    static int onResize(int rows, int cols, VTermStateFields *fields, void *user)
    {
        QVteImpl *self = static_cast<QVteImpl *>(user);
        if(!self || !fields) {
            return 1;
        }
        self->m_rows = rows;
        self->m_cols = cols;

        // Sync active screen cursor with libvterm before QKxScreen reflow maps it.
        const bool inAlt = (self->m_screen == self->m_appScreen);
        if(!inAlt) {
            if(self->m_cmdScreen) {
                TermCursor tc = self->m_cmdScreen->cursorNow();
                tc.x = qMax(0, fields->pos.col);
                tc.y = qMax(0, fields->pos.row);
                tc.cs = fields->at_phantom ? TermCursor::CS_WrapNext : TermCursor::CS_Normal;
                self->m_cmdScreen->updateCursor(tc);

                TermCursor ts = self->m_cmdScreen->restoreCursor();
                ts.x = qMax(0, fields->saved_pos.col);
                ts.y = qMax(0, fields->saved_pos.row);
                ts.cs = fields->saved_at_phantom ? TermCursor::CS_WrapNext : TermCursor::CS_Normal;
                self->m_cmdScreen->saveCursor(ts);
            }
        }else{
            if(self->m_appScreen) {
                TermCursor tc = self->m_appScreen->cursorNow();
                tc.x = qMax(0, fields->pos.col);
                tc.y = qMax(0, fields->pos.row);
                tc.cs = fields->at_phantom ? TermCursor::CS_WrapNext : TermCursor::CS_Normal;
                self->m_appScreen->updateCursor(tc);
            }
            if(self->m_cmdScreen) {
                // While in altscreen, libvterm's saved_pos holds the primary screen cursor.
                TermCursor ts = self->m_cmdScreen->cursorNow();
                ts.x = qMax(0, fields->saved_pos.col);
                ts.y = qMax(0, fields->saved_pos.row);
                ts.cs = fields->saved_at_phantom ? TermCursor::CS_WrapNext : TermCursor::CS_Normal;
                self->m_cmdScreen->updateCursor(ts);
                self->m_cmdScreen->saveCursor(ts);
            }
        }

        // Perform CJK-safe bidirectional reflow on primary screen and non-reflow resize on alt screen.
        self->m_appScreen->resize(rows, cols);
        self->m_cmdScreen->resize(rows, cols);

        // Reallocate libvterm lineinfos for both primary and altscreen using the same allocator.
        for(int bufidx = 0; bufidx < 2; ++bufidx) {
            if(!fields->lineinfos[bufidx]) {
                continue;
            }
            VTermLineInfo *newInfo = static_cast<VTermLineInfo *>(calloc(size_t(rows), sizeof(VTermLineInfo)));
            QKxScreen *scr = (bufidx == 0) ? self->m_cmdScreen.data() : self->m_appScreen.data();
            if(newInfo && scr) {
                const int histOffset = scr->history() ? scr->history()->lineCount() : 0;
                for(int r = 0; r < rows; ++r) {
                    const TermLine tl = scr->lineAt(histOffset + r);
                    newInfo[r].continuation = (!tl.cs.isEmpty() && tl.cs.at(0).wrap) ? 1u : 0u;
                    if(tl.t == TS_DoubleWidth) {
                        newInfo[r].doublewidth = 1u;
                    }else if(tl.t == TS_TopHalf) {
                        newInfo[r].doublewidth = 1u;
                        newInfo[r].doubleheight = 1u;
                    }else if(tl.t == TS_BottomHalf) {
                        newInfo[r].doublewidth = 1u;
                        newInfo[r].doubleheight = 2u;
                    }
                }
            }
            free(fields->lineinfos[bufidx]);
            fields->lineinfos[bufidx] = newInfo;
        }

        if(!inAlt) {
            if(self->m_cmdScreen) {
                TermCursor cur = self->m_cmdScreen->cursorNow();
                fields->pos.row = qBound(0, cur.y, qMax(0, rows - 1));
                fields->pos.col = qBound(0, cur.x, qMax(0, cols - 1));
                fields->at_phantom = (cur.cs == TermCursor::CS_WrapNext) ? 1 : 0;

                TermCursor sav = self->m_cmdScreen->restoreCursor();
                fields->saved_pos.row = qBound(0, sav.y, qMax(0, rows - 1));
                fields->saved_pos.col = qBound(0, sav.x, qMax(0, cols - 1));
                fields->saved_at_phantom = (sav.cs == TermCursor::CS_WrapNext) ? 1 : 0;
            }
        }else{
            if(self->m_appScreen) {
                TermCursor cur = self->m_appScreen->cursorNow();
                fields->pos.row = qBound(0, cur.y, qMax(0, rows - 1));
                fields->pos.col = qBound(0, cur.x, qMax(0, cols - 1));
                fields->at_phantom = (cur.cs == TermCursor::CS_WrapNext) ? 1 : 0;
            }
            if(self->m_cmdScreen) {
                TermCursor cmdCur = self->m_cmdScreen->cursorNow();
                fields->saved_pos.row = qBound(0, cmdCur.y, qMax(0, rows - 1));
                fields->saved_pos.col = qBound(0, cmdCur.x, qMax(0, cols - 1));
                fields->saved_at_phantom = (cmdCur.cs == TermCursor::CS_WrapNext) ? 1 : 0;
            }
        }

        self->m_flags |= QVteImpl::UF_FullScreen;
        return 1;
    }

    static int onSetLineInfo(int row, const VTermLineInfo *newinfo, const VTermLineInfo *oldinfo, void *user)
    {
        Q_UNUSED(oldinfo)
        QVteImpl *self = static_cast<QVteImpl *>(user);
        if(!self || !self->m_screen || !newinfo) {
            return 1;
        }
        TermTextSize ts = convertLineTextSize(newinfo->doublewidth, newinfo->doubleheight);
        self->m_screen->setLineInfo(row, newinfo->continuation != 0, ts);
        return 1;
    }

    static int onSbClear(void *user)
    {
        QVteImpl *self = static_cast<QVteImpl *>(user);
        if(self && self->m_cmdScreen) {
            self->m_cmdScreen->cleanHistory();
            self->m_flags |= QVteImpl::UF_FullScreen;
        }
        return 1;
    }

    static int onFallbackCsi(const char *leader, const long args[], int argcount,
                             const char *intermed, char command, void *user)
    {
        QVteImpl *self = static_cast<QVteImpl *>(user);
        if(!self) {
            return 0;
        }
        // CSI ? 996 n : Color scheme dark/light query (contour/modern TUI convention)
        if(leader && leader[0] == '?' && leader[1] == '\0'
           && (!intermed || intermed[0] == '\0')
           && command == 'n' && argcount >= 1 && CSI_ARG(args[0]) == 996) {
            self->queryColorScheme();
            return 1;
        }
        // Kitty Keyboard Protocol: CSI ? u / CSI > flags u / CSI < count u / CSI = flags ; mode u
        if(leader && leader[0] != '\0' && leader[1] == '\0'
           && (!intermed || intermed[0] == '\0')
           && command == 'u') {
            QVector<unsigned int> &stack = (self->m_screen == self->m_appScreen)
                ? self->m_kittyStackApp : self->m_kittyStackMain;
            char pfx = leader[0];
            if(pfx == '?') {
                unsigned int cur = stack.isEmpty() ? 0u : stack.back();
                char rep[32];
                int cnt = snprintf(rep, sizeof(rep), "\033[?%uu", cur);
                if(cnt > 0 && cnt < int(sizeof(rep))) {
                    self->ttyWrite(rep, size_t(cnt));
                }
                return 1;
            }else if(pfx == '>') {
                unsigned int nextFlags = (argcount >= 1 && !CSI_ARG_IS_MISSING(args[0]))
                    ? (static_cast<unsigned int>(CSI_ARG(args[0])) & 0x1Fu) : 0u;
                if(stack.size() >= 16) {
                    stack.removeFirst();
                }
                stack.append(nextFlags);
                return 1;
            }else if(pfx == '<') {
                long cnt = (argcount >= 1) ? CSI_ARG_COUNT(args[0]) : 1;
                while(cnt > 0 && !stack.isEmpty()) {
                    stack.removeLast();
                    --cnt;
                }
                return 1;
            }else if(pfx == '=') {
                unsigned int req = (argcount >= 1 && !CSI_ARG_IS_MISSING(args[0]))
                    ? (static_cast<unsigned int>(CSI_ARG(args[0])) & 0x1Fu) : 0u;
                long opMode = (argcount >= 2) ? CSI_ARG_OR(args[1], 1) : 1;
                if(stack.isEmpty()) {
                    stack.append(0u);
                }
                if(opMode == 1) {
                    stack.back() = req;
                }else if(opMode == 2) {
                    stack.back() |= req;
                }else if(opMode == 3) {
                    stack.back() &= ~req;
                }
                return 1;
            }
        }
        // xterm modifyOtherKeys: CSI > 4 ; level m
        if(leader && leader[0] == '>' && leader[1] == '\0'
           && (!intermed || intermed[0] == '\0')
           && command == 'm' && argcount >= 1 && CSI_ARG(args[0]) == 4) {
            long lvl = (argcount >= 2 && !CSI_ARG_IS_MISSING(args[1])) ? CSI_ARG(args[1]) : 0;
            int clamped = (lvl >= 0 && lvl <= 2) ? int(lvl) : 0;
            if(self->m_screen == self->m_appScreen) {
                self->m_modifyOtherKeysApp = clamped;
            }else{
                self->m_modifyOtherKeysMain = clamped;
            }
            return 1;
        }
        return 0;
    }

    static int onFallbackOsc(int command, VTermStringFragment frag, void *user)
    {
        QVteImpl *self = static_cast<QVteImpl *>(user);
        if(!self) {
            return 0;
        }
        if(command != 4 && command != 7 && command != 9 && command != 10 && command != 11
           && command != 12 && command != 99 && command != 104 && command != 777) {
            return 0;
        }
        if(frag.initial) {
            self->m_oscBuf.clear();
        }
        if(frag.str && frag.len > 0 && self->m_oscBuf.size() < MAX_OSC_PAYLOAD_BYTES) {
            int take = qMin(int(frag.len), MAX_OSC_PAYLOAD_BYTES - self->m_oscBuf.size());
            self->m_oscBuf.append(frag.str, take);
        }
        if(frag.final) {
            QString payload = QString::fromUtf8(self->m_oscBuf);
            self->m_oscBuf.clear();
            if(command == 4) {
                self->handleOsc4(payload);
            }else if(command == 7) {
                self->handleOsc7(payload);
            }else if(command >= 10 && command <= 12) {
                self->handleOscDynamicColor(command, payload);
            }else if(command == 104) {
                if(self->m_screen) {
                    self->m_screen->resetColor(payload.toInt());
                }
            }else if(command == 9 || command == 99 || command == 777) {
                self->handleOscNotification(command, payload);
            }
        }
        return 1;
    }

    static int onSelectionSet(VTermSelectionMask mask, VTermStringFragment frag, void *user)
    {
        Q_UNUSED(mask)
        QVteImpl *self = static_cast<QVteImpl *>(user);
        if(!self) {
            return 0;
        }
        if(frag.initial) {
            self->m_clipBuf.clear();
            self->m_clipOverflow = false;
        }
        if(!self->m_clipOverflow && frag.str && frag.len > 0) {
            if(self->m_clipBuf.size() + int(frag.len) > MAX_CLIPBOARD_BYTES) {
                self->m_clipBuf.clear();
                self->m_clipBuf.squeeze();
                self->m_clipOverflow = true;
            }else{
                self->m_clipBuf.append(frag.str, int(frag.len));
            }
        }
        if(frag.final) {
            if(!self->m_clipOverflow) {
                self->applyClipboard(self->m_clipBuf);
            }
            self->m_clipBuf.clear();
            if(self->m_clipBuf.capacity() > 4096) {
                self->m_clipBuf.squeeze();
            }
            self->m_clipOverflow = false;
        }
        return 1;
    }

    static int onSelectionQuery(VTermSelectionMask mask, void *user)
    {
        Q_UNUSED(mask)
        Q_UNUSED(user)
        // Security: block remote OSC 52 '?' clipboard read requests.
        return 0;
    }
};

static void *vtermAllocMalloc(size_t size, void *allocdata)
{
    Q_UNUSED(allocdata)
    return calloc(1, size > 0 ? size : 1);
}

static void vtermAllocFree(void *ptr, void *allocdata)
{
    Q_UNUSED(allocdata)
    free(ptr);
}

static const VTermAllocatorFunctions s_vtermAllocator = {
    &vtermAllocMalloc,
    &vtermAllocFree
};

static const VTermStateCallbacks s_stateCallbacks = {
    &LibVTermBridge::onPutGlyph,
    &LibVTermBridge::onMoveCursor,
    &LibVTermBridge::onScrollRect,
    &LibVTermBridge::onMoveRect,
    &LibVTermBridge::onErase,
    &LibVTermBridge::onInitPen,
    &LibVTermBridge::onSetPenAttr,
    &LibVTermBridge::onSetTermProp,
    &LibVTermBridge::onBell,
    &LibVTermBridge::onResize,
    &LibVTermBridge::onSetLineInfo,
    &LibVTermBridge::onSbClear
};

static const VTermStateFallbacks s_stateFallbacks = {
    nullptr,
    &LibVTermBridge::onFallbackCsi,
    &LibVTermBridge::onFallbackOsc,
    nullptr,
    nullptr,
    nullptr,
    nullptr
};

static const VTermSelectionCallbacks s_selectionCallbacks = {
    &LibVTermBridge::onSelectionSet,
    &LibVTermBridge::onSelectionQuery
};

void QVteImpl::cbOutput(const char *s, size_t len, void *user)
{
    QVteImpl *self = static_cast<QVteImpl *>(user);
    if(self && s && len > 0) {
        self->ttyWrite(s, len);
    }
}

QVteImpl::QVteImpl(QObject *parent)
    : QObject(parent)
    , m_codec(nullptr)
    , m_syncTimer(nullptr)
    , m_vt(nullptr)
    , m_state(nullptr)
    , m_rows(40)
    , m_cols(80)
    , m_syncOutput(false)
    , m_code(QString::fromLatin1(DEFAULT_TEXT_CODEC))
    , m_clipOverflow(false)
    , m_modifyOtherKeysMain(0)
    , m_modifyOtherKeysApp(0)
    , m_osc99PendingStartedMs(0)
{
    m_cmdScreen = new QKxScreen(this);
    m_cmdScreen->setHistory(new QKxHistoryBuffer(this));
    m_appScreen = new QKxScreen(this);
    m_appScreen->setHistory(new QKxHistoryNone(this));
    m_screen = m_cmdScreen;

    m_syncTimer = new QTimer(this);
    m_syncTimer->setSingleShot(true);
    QObject::connect(m_syncTimer, &QTimer::timeout, this, [this]() {
        m_syncOutput = false;
        flushContentChanged();
    });

    initVTerm();
}

QVteImpl::~QVteImpl()
{
    if(m_vt) {
        vterm_free(m_vt);
        m_vt = nullptr;
        m_state = nullptr;
    }
    delete m_cmdScreen;
    delete m_appScreen;
}

void QVteImpl::initVTerm()
{
    VTermBuilder builder;
    memset(&builder, 0, sizeof(builder));
    builder.rows = m_rows;
    builder.cols = m_cols;
    builder.allocator = &s_vtermAllocator;
    builder.allocdata = nullptr;

    m_vt = vterm_build(&builder);
    vterm_set_utf8(m_vt, 1);
    vterm_output_set_callback(m_vt, &QVteImpl::cbOutput, this);

    m_state = vterm_obtain_state(m_vt);
    vterm_state_set_bold_highbright(m_state, 0);
    vterm_state_set_callbacks(m_state, &s_stateCallbacks, this);
    vterm_state_set_unrecognised_fallbacks(m_state, &s_stateFallbacks, this);
    vterm_state_set_selection_callbacks(m_state, &s_selectionCallbacks, this, m_selBuf, sizeof(m_selBuf));
    vterm_state_reset(m_state, 1);
    m_flags = UpdateFlags();
}

void QVteImpl::setFont(const QFont &ft)
{
    m_font = ft;
}

void QVteImpl::setColorSchema(QKxColorSchema *schema)
{
    m_colorSchema = schema;
}

QString QVteImpl::textCodec() const
{
    return m_code;
}

void QVteImpl::setTextCodec(const QString &code)
{
    if(m_code != code) {
        m_code = code;
        m_codec = nullptr;
        m_bufLeft.clear();
    }
}

bool QVteImpl::isUtf8Codec() const
{
    QString key = m_code.trimmed();
    return key.isEmpty()
        || key.compare(QStringLiteral("UTF-8"), Qt::CaseInsensitive) == 0
        || key.compare(QStringLiteral("UTF8"), Qt::CaseInsensitive) == 0;
}

QTextCodec *QVteImpl::getTextCodec()
{
    if(m_codec == nullptr) {
        QString key = m_code.trimmed();
        if(isUtf8Codec()) {
            m_codec = QTextCodec::codecForName("UTF-8");
        }else if(key.compare(QStringLiteral("ANSI"), Qt::CaseInsensitive) == 0
                 || key.compare(QStringLiteral("Default"), Qt::CaseInsensitive) == 0
                 || key.compare(QStringLiteral("System"), Qt::CaseInsensitive) == 0) {
            m_codec = QTextCodec::codecForLocale();
        }else{
            m_codec = QTextCodec::codecForName(key.toUtf8());
        }
        if(m_codec == nullptr) {
            m_codec = QTextCodec::codecForName("UTF-8");
        }
        if(m_codec == nullptr) {
            m_codec = QTextCodec::codecForLocale();
        }
    }
    return m_codec;
}

void QVteImpl::flushContentChanged()
{
    if(m_flags) {
        bool full = m_flags.testFlag(UF_FullScreen);
        m_flags = UpdateFlags();
        emit contentChanged(full);
    }
}

void QVteImpl::process(const QByteArray &data)
{
    if(data.isEmpty() || !m_vt) {
        return;
    }
    if(isUtf8Codec()) {
        vterm_input_write(m_vt, data.constData(), size_t(data.size()));
    }else{
        QTextCodec *codec = getTextCodec();
        QByteArray buf = m_bufLeft.isEmpty() ? data : (m_bufLeft + data);
        m_bufLeft.clear();
        QTextCodec::ConverterState left;
        QString utf16Text = codec->toUnicode(buf.constData(), buf.length(), &left);
        int cnt = left.remainingChars;
        if(cnt > 0 && cnt <= buf.length()) {
            m_bufLeft = buf.right(cnt);
        }
        QByteArray utf8 = utf16Text.toUtf8();
        if(!utf8.isEmpty()) {
            vterm_input_write(m_vt, utf8.constData(), size_t(utf8.size()));
        }
    }
    if(!m_syncOutput) {
        flushContentChanged();
    }
}

void QVteImpl::unicodeProcess(const QString &data)
{
    if(data.isEmpty() || !m_vt) {
        return;
    }
    QByteArray utf8 = data.toUtf8();
    vterm_input_write(m_vt, utf8.constData(), size_t(utf8.size()));
    if(!m_syncOutput) {
        flushContentChanged();
    }
}

void QVteImpl::resize(int rows, int cols)
{
    if(rows < 2) {
        rows = 2;
    }
    if(cols < 10) {
        cols = 10;
    }
    if(!m_vt) {
        return;
    }
    if(rows == m_rows && cols == m_cols) {
        return;
    }
    vterm_set_size(m_vt, rows, cols);
    if(!m_syncOutput) {
        flushContentChanged();
    }
}

void QVteImpl::reset()
{
    m_bufLeft.clear();
    m_titleBuf.clear();
    m_oscBuf.clear();
    m_clipBuf.clear();
    m_clipOverflow = false;
    m_syncOutput = false;
    if(m_syncTimer) {
        m_syncTimer->stop();
    }
    m_penAttrs.reset();
    m_kittyStackMain.clear();
    m_kittyStackApp.clear();
    m_modifyOtherKeysMain = 0;
    m_modifyOtherKeysApp = 0;
    m_osc99PendingId.clear();
    m_osc99PendingTitle.clear();
    m_osc99PendingBody.clear();
    m_osc99PendingStartedMs = 0;
    if(m_state) {
        vterm_state_reset(m_state, 1);
    }
    m_screen = m_cmdScreen;
}

unsigned int QVteImpl::states()
{
    unsigned int out = TF_DECANM | TF_UTF8;
    if(!m_state) {
        return out | TF_DECAWM | TF_DECTCEM;
    }
    VTermStateModeSnapshot snap;
    vterm_state_get_mode_snapshot(m_state, &snap);

    if(snap.cursor_keys)    out |= TF_DECCKM;
    if(snap.keypad)         out |= TF_DECKPAM;
    if(snap.newline)        out |= TF_LNM;
    if(snap.autowrap)       out |= TF_DECAWM;
    if(snap.cursor_visible) out |= TF_DECTCEM;
    if(snap.alt_screen)     out |= TF_SCREEN;
    if(snap.origin)         out |= TF_DECOM;
    if(snap.screen_reverse) out |= TF_DECSCNM;
    if(snap.insert)         out |= TF_IRM;

    if(snap.mouse_x10)       out |= TF_MOUSE_9;
    if(snap.mouse_highlight) out |= TF_MOUSE_1001;
    if(snap.mouse_flags & 0x04) {
        out |= TF_MOUSE_1003;
    }else if(snap.mouse_flags & 0x02) {
        out |= TF_MOUSE_1002;
    }else if(snap.mouse_flags & 0x01) {
        out |= TF_MOUSE_1000;
    }
    if(snap.mouse_protocol == 2) {
        out |= TF_MOUSE_1006;
    }else if(snap.mouse_protocol == 3) {
        out |= TF_MOUSE_1015;
    }
    return out;
}

bool QVteImpl::isAnsiMode() const
{
    return true;
}

bool QVteImpl::bracketedPaste() const
{
    if(!m_state) {
        return false;
    }
    VTermStateModeSnapshot snap;
    vterm_state_get_mode_snapshot(m_state, &snap);
    return snap.bracketpaste != 0;
}

bool QVteImpl::focusReporting() const
{
    if(!m_state) {
        return false;
    }
    VTermStateModeSnapshot snap;
    vterm_state_get_mode_snapshot(m_state, &snap);
    return snap.report_focus != 0;
}

unsigned int QVteImpl::kittyKeyboardFlags() const
{
    const QVector<unsigned int> &stack = (m_screen == m_appScreen) ? m_kittyStackApp : m_kittyStackMain;
    return stack.isEmpty() ? 0u : stack.back();
}

int QVteImpl::modifyOtherKeysLevel() const
{
    return (m_screen == m_appScreen) ? m_modifyOtherKeysApp : m_modifyOtherKeysMain;
}

QKxScreen *QVteImpl::screen()
{
    return m_screen;
}

bool QVteImpl::appMode()
{
    unsigned int _states = states();
    return (_states & (TF_DECCKM | TF_SCREEN)) != 0;
}

bool QVteImpl::isAltScreen() const
{
    return (m_screen == m_appScreen);
}

void QVteImpl::clearAll()
{
    m_cmdScreen->clearAll();
    m_appScreen->clearAll();
    reset();
    emit screenChanged();
    m_flags |= UF_FullScreen;
    flushContentChanged();
}

int QVteImpl::historySize()
{
    return qMax(m_cmdScreen->history()->maxLine(),
                m_appScreen->history()->maxLine());
}

void QVteImpl::setHistorySize(int s)
{
    m_cmdScreen->history()->setMaxLine(s);
    m_appScreen->history()->setMaxLine(s);
}

void QVteImpl::setHistoryFile(const QString &file)
{
    m_cmdScreen->setHistoryFile(file);
}

void QVteImpl::stopHistoryFile()
{
    m_cmdScreen->stopHistoryFile();
}

void QVteImpl::cleanHistory()
{
    m_cmdScreen->cleanHistory();
    m_flags |= UF_FullScreen;
    flushContentChanged();
}

void QVteImpl::cleanScreen()
{
    m_cmdScreen->clearScreen();
    if(m_vt && !isAltScreen()) {
        // Keep libvterm's internal screen and cursor synchronized at (0, 0)
        // so subsequent remote output starts at the top row instead of jumping back.
        static const char kResetSeq[] = "\033[2J\033[H";
        vterm_input_write(m_vt, kResetSeq, sizeof(kResetSeq) - 1);
    }
    m_flags |= UF_FullScreen;
    flushContentChanged();
}

void QVteImpl::cleanAll()
{
    m_cmdScreen->clearAll();
    if(m_vt && !isAltScreen()) {
        static const char kResetSeq[] = "\033[2J\033[H";
        vterm_input_write(m_vt, kResetSeq, sizeof(kResetSeq) - 1);
    }
    m_cmdScreen->cleanHistory();
    m_flags |= UF_FullScreen;
    flushContentChanged();
}

bool QVteImpl::hasHistoryFile() const
{
    return m_cmdScreen->hasHistoryFile();
}

void QVteImpl::resetState()
{
    m_screen = m_cmdScreen;
    m_appScreen->clearScreen();
    m_cmdScreen->clearScreen();
    reset();
    emit screenChanged();
    m_flags |= UF_FullScreen;
    flushContentChanged();
}

void QVteImpl::ttyWrite(const char *s, size_t len)
{
    emit sendData(QByteArray(s, int(len)));
}

void QVteImpl::ttyWrite(const char *s)
{
    emit sendData(QByteArray(s));
}

void QVteImpl::handleOsc4(const QString &payload)
{
    if(!m_colorSchema) {
        return;
    }
    const QStringList parts = payload.split(QLatin1Char(';'));
    for(int i = 0; i + 1 < parts.size(); i += 2) {
        bool ok = false;
        int idx = parts.at(i).toInt(&ok);
        if(!ok || idx < 0 || idx > 255) {
            continue;
        }
        const QString &spec = parts.at(i + 1);
        if(spec == QLatin1String("?")) {
            QColor clr = m_colorSchema->index(idx);
            if(clr.isValid()) {
                char buf[64] = {0};
                int cnt = snprintf(buf, sizeof(buf), "\033]4;%d;rgb:%02x%02x/%02x%02x/%02x%02x\033\\",
                                   idx, clr.red(), clr.red(), clr.green(), clr.green(), clr.blue(), clr.blue());
                if(cnt > 0 && cnt < int(sizeof(buf))) {
                    ttyWrite(buf, size_t(cnt));
                }
            }
        }
    }
}

void QVteImpl::handleOscDynamicColor(int osc, const QString &payload)
{
    if(!m_colorSchema) {
        return;
    }
    // Support both single query (\033]10;?\007) and chained queries (\033]10;?;?\007 -> OSC 10, 11, 12).
    const QStringList parts = payload.split(QLatin1Char(';'));
    for(int i = 0; i < parts.size(); ++i) {
        int curOsc = osc + i;
        if(curOsc < 10 || curOsc > 12) {
            break;
        }
        if(parts.at(i) != QLatin1String("?")) {
            continue;
        }
        QColor clr;
        if(curOsc == 10) {
            clr = m_colorSchema->foreground();
        }else if(curOsc == 11) {
            clr = m_colorSchema->background();
        }else if(curOsc == 12) {
            clr = m_colorSchema->cursor();
        }
        if(!clr.isValid()) {
            continue;
        }
        char buf[64] = {0};
        int cnt = snprintf(buf, sizeof(buf), "\033]%d;rgb:%02x%02x/%02x%02x/%02x%02x\033\\",
                           curOsc, clr.red(), clr.red(), clr.green(), clr.green(), clr.blue(), clr.blue());
        if(cnt > 0 && cnt < int(sizeof(buf))) {
            ttyWrite(buf, size_t(cnt));
        }
    }
}

void QVteImpl::handleOscNotification(int osc, const QString &payload)
{
    QString title;
    QString body;
    if(osc == 9) {
        if(payload.isEmpty() || payload == QLatin1String("4") || payload.startsWith(QLatin1String("4;"))
           || payload == QLatin1String("9") || payload.startsWith(QLatin1String("9;"))) {
            return;
        }
        body = payload.trimmed();
    }else if(osc == 99) {
        int sep = payload.indexOf(QLatin1Char(';'));
        if(sep < 0) {
            return;
        }
        const QString meta = payload.left(sep);
        const QString text = payload.mid(sep + 1).trimmed();
        bool done = true;
        bool isBody = false;
        QString id;
        if(!meta.isEmpty()) {
            const QStringList kvs = meta.split(QLatin1Char(':'), QString::SkipEmptyParts);
            for(int i = 0; i < kvs.size(); ++i) {
                const QString &kv = kvs.at(i);
                int eq = kv.indexOf(QLatin1Char('='));
                if(eq <= 0) {
                    continue;
                }
                const QString k = kv.left(eq);
                const QString v = kv.mid(eq + 1);
                if(k == QLatin1String("d")) {
                    done = (v != QLatin1String("0"));
                }else if(k == QLatin1String("p")) {
                    isBody = (v == QLatin1String("body"));
                }else if(k == QLatin1String("i")) {
                    id = v;
                }
            }
        }
        const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
        if(m_osc99PendingStartedMs > 0 && (nowMs - m_osc99PendingStartedMs) > OSC99_PENDING_TTL_MS) {
            m_osc99PendingId.clear();
            m_osc99PendingTitle.clear();
            m_osc99PendingBody.clear();
            m_osc99PendingStartedMs = 0;
        }
        if(id != m_osc99PendingId || m_osc99PendingStartedMs == 0) {
            m_osc99PendingId = id;
            m_osc99PendingTitle.clear();
            m_osc99PendingBody.clear();
            m_osc99PendingStartedMs = nowMs;
        }
        if(!text.isEmpty()) {
            const int curTotal = m_osc99PendingTitle.size() + m_osc99PendingBody.size();
            const int remain = MAX_OSC99_TOTAL_CHARS - curTotal;
            if(remain > 0) {
                QString &dst = isBody ? m_osc99PendingBody : m_osc99PendingTitle;
                if(!dst.isEmpty() && remain > 1) {
                    dst.append(QLatin1Char(' '));
                    dst.append(text.left(remain - 1));
                }else if(dst.isEmpty()) {
                    dst.append(text.left(remain));
                }
            }
        }
        if(!done) {
            return;
        }
        title = m_osc99PendingTitle;
        body = m_osc99PendingBody;
        m_osc99PendingId.clear();
        m_osc99PendingTitle.clear();
        m_osc99PendingBody.clear();
        m_osc99PendingStartedMs = 0;
    }else if(osc == 777) {
        if(!payload.startsWith(QLatin1String("notify;"))) {
            return;
        }
        QString rest = payload.mid(7);
        int sep = rest.indexOf(QLatin1Char(';'));
        if(sep >= 0) {
            title = rest.left(sep).trimmed();
            body = rest.mid(sep + 1).trimmed();
        }else{
            title = rest.trimmed();
        }
    }
    if(title.isEmpty() && !body.isEmpty()) {
        int sep = body.indexOf(QLatin1String(": "));
        if(sep > 0 && sep + 2 < body.length()) {
            title = body.left(sep).trimmed();
            body = body.mid(sep + 2).trimmed();
        }
    }
    if(title.isEmpty() && body.isEmpty()) {
        return;
    }
    emit desktopNotification(title, body);
}

void QVteImpl::handleOsc7(const QString &payload)
{
    QString raw = payload.trimmed();
    if(raw.isEmpty()) {
        return;
    }
    QString dir;
    if(raw.startsWith(QLatin1String("file://"), Qt::CaseInsensitive)) {
        QUrl url(raw);
        if(url.isValid()) {
            dir = url.path();
        }
    }else if(raw.startsWith(QLatin1Char('/')) || raw.startsWith(QLatin1Char('~'))) {
        dir = raw;
    }
    if(dir.isEmpty()) {
        return;
    }
    for(int i = 0; i < dir.size(); ++i) {
        const ushort uc = dir.at(i).unicode();
        if(uc < 0x20 || uc == 0x7F) {
            return;
        }
    }
    if(dir.size() > 1 && dir.endsWith(QLatin1Char('/'))) {
        dir.chop(1);
    }
    emit workingDirectoryChanged(dir);
}

void QVteImpl::queryColorScheme()
{
    if(!m_colorSchema) {
        return;
    }
    QColor bg = m_colorSchema->background();
    if(!bg.isValid()) {
        return;
    }
    int luminance = bg.red() * 299 + bg.green() * 587 + bg.blue() * 114;
    if(luminance >= 128000) {
        ttyWrite("\033[?997;2n");
    }else{
        ttyWrite("\033[?997;1n");
    }
}

void QVteImpl::applyClipboard(const QByteArray &utf8Data)
{
    QString text = QString::fromUtf8(utf8Data);
    if(QClipboard *clip = QGuiApplication::clipboard()) {
        clip->setText(text);
    }
}
