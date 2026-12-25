/*******************************************************************************************
*
* Copyright (C) 2026 FOSTerm Contributors. All Rights Reserved.
*
*   this file is used under the terms of the Apache License, Version 2.0
* more information follow the website: https://www.apache.org/licenses/LICENSE-2.0.txt
*
*******************************************************************************************/

#ifndef QKXBOXDRAWING_H
#define QKXBOXDRAWING_H

#include <QColor>
#include <QPainter>
#include <QPen>
#include <QRect>
#include <QtMath>

namespace QKxBoxDrawing {

// Pixel-exact geometric rendering for Unicode Box Drawing (U+2500..U+257F)
// and Block Elements (U+2580..U+259F). Rendering these directly across the
// full cell height avoids vertical seams caused by font glyph ascent/descent
// gaps or underline/line-spacing padding in TUI scrollbars and pane borders.

enum ArmStyle {
    ArmNone   = 0,
    ArmLight  = 1,
    ArmHeavy  = 2,
    ArmDouble = 3
};

struct BoxArms {
    ArmStyle left;
    ArmStyle right;
    ArmStyle up;
    ArmStyle down;
};

inline bool lookupBoxArms(char32_t cp, BoxArms *out)
{
    // Encodes standard non-dashed, non-rounded, non-diagonal U+2500..U+257F glyphs.
    ArmStyle l = ArmNone, r = ArmNone, u = ArmNone, d = ArmNone;
    switch(cp) {
    case 0x2500: l = ArmLight;  r = ArmLight;  break;
    case 0x2501: l = ArmHeavy;  r = ArmHeavy;  break;
    case 0x2502: u = ArmLight;  d = ArmLight;  break;
    case 0x2503: u = ArmHeavy;  d = ArmHeavy;  break;

    case 0x250C: r = ArmLight;  d = ArmLight;  break;
    case 0x250D: r = ArmHeavy;  d = ArmLight;  break;
    case 0x250E: r = ArmLight;  d = ArmHeavy;  break;
    case 0x250F: r = ArmHeavy;  d = ArmHeavy;  break;

    case 0x2510: l = ArmLight;  d = ArmLight;  break;
    case 0x2511: l = ArmHeavy;  d = ArmLight;  break;
    case 0x2512: l = ArmLight;  d = ArmHeavy;  break;
    case 0x2513: l = ArmHeavy;  d = ArmHeavy;  break;

    case 0x2514: r = ArmLight;  u = ArmLight;  break;
    case 0x2515: r = ArmHeavy;  u = ArmLight;  break;
    case 0x2516: r = ArmLight;  u = ArmHeavy;  break;
    case 0x2517: r = ArmHeavy;  u = ArmHeavy;  break;

    case 0x2518: l = ArmLight;  u = ArmLight;  break;
    case 0x2519: l = ArmHeavy;  u = ArmLight;  break;
    case 0x251A: l = ArmLight;  u = ArmHeavy;  break;
    case 0x251B: l = ArmHeavy;  u = ArmHeavy;  break;

    case 0x251C: r = ArmLight;  u = ArmLight;  d = ArmLight;  break;
    case 0x251D: r = ArmHeavy;  u = ArmLight;  d = ArmLight;  break;
    case 0x251E: r = ArmLight;  u = ArmHeavy;  d = ArmLight;  break;
    case 0x251F: r = ArmLight;  u = ArmLight;  d = ArmHeavy;  break;
    case 0x2520: r = ArmLight;  u = ArmHeavy;  d = ArmHeavy;  break;
    case 0x2521: r = ArmHeavy;  u = ArmHeavy;  d = ArmLight;  break;
    case 0x2522: r = ArmHeavy;  u = ArmLight;  d = ArmHeavy;  break;
    case 0x2523: r = ArmHeavy;  u = ArmHeavy;  d = ArmHeavy;  break;

    case 0x2524: l = ArmLight;  u = ArmLight;  d = ArmLight;  break;
    case 0x2525: l = ArmHeavy;  u = ArmLight;  d = ArmLight;  break;
    case 0x2526: l = ArmLight;  u = ArmHeavy;  d = ArmLight;  break;
    case 0x2527: l = ArmLight;  u = ArmLight;  d = ArmHeavy;  break;
    case 0x2528: l = ArmLight;  u = ArmHeavy;  d = ArmHeavy;  break;
    case 0x2529: l = ArmHeavy;  u = ArmHeavy;  d = ArmLight;  break;
    case 0x252A: l = ArmHeavy;  u = ArmLight;  d = ArmHeavy;  break;
    case 0x252B: l = ArmHeavy;  u = ArmHeavy;  d = ArmHeavy;  break;

    case 0x252C: l = ArmLight;  r = ArmLight;  d = ArmLight;  break;
    case 0x252D: l = ArmHeavy;  r = ArmLight;  d = ArmLight;  break;
    case 0x252E: l = ArmLight;  r = ArmHeavy;  d = ArmLight;  break;
    case 0x252F: l = ArmHeavy;  r = ArmHeavy;  d = ArmLight;  break;
    case 0x2530: l = ArmLight;  r = ArmLight;  d = ArmHeavy;  break;
    case 0x2531: l = ArmHeavy;  r = ArmLight;  d = ArmHeavy;  break;
    case 0x2532: l = ArmLight;  r = ArmHeavy;  d = ArmHeavy;  break;
    case 0x2533: l = ArmHeavy;  r = ArmHeavy;  d = ArmHeavy;  break;

    case 0x2534: l = ArmLight;  r = ArmLight;  u = ArmLight;  break;
    case 0x2535: l = ArmHeavy;  r = ArmLight;  u = ArmLight;  break;
    case 0x2536: l = ArmLight;  r = ArmHeavy;  u = ArmLight;  break;
    case 0x2537: l = ArmHeavy;  r = ArmHeavy;  u = ArmLight;  break;
    case 0x2538: l = ArmLight;  r = ArmLight;  u = ArmHeavy;  break;
    case 0x2539: l = ArmHeavy;  r = ArmLight;  u = ArmHeavy;  break;
    case 0x253A: l = ArmLight;  r = ArmHeavy;  u = ArmHeavy;  break;
    case 0x253B: l = ArmHeavy;  r = ArmHeavy;  u = ArmHeavy;  break;

    case 0x253C: l = ArmLight;  r = ArmLight;  u = ArmLight;  d = ArmLight;  break;
    case 0x253D: l = ArmHeavy;  r = ArmLight;  u = ArmLight;  d = ArmLight;  break;
    case 0x253E: l = ArmLight;  r = ArmHeavy;  u = ArmLight;  d = ArmLight;  break;
    case 0x253F: l = ArmHeavy;  r = ArmHeavy;  u = ArmLight;  d = ArmLight;  break;
    case 0x2540: l = ArmLight;  r = ArmLight;  u = ArmHeavy;  d = ArmLight;  break;
    case 0x2541: l = ArmLight;  r = ArmLight;  u = ArmLight;  d = ArmHeavy;  break;
    case 0x2542: l = ArmLight;  r = ArmLight;  u = ArmHeavy;  d = ArmHeavy;  break;
    case 0x2543: l = ArmHeavy;  r = ArmLight;  u = ArmHeavy;  d = ArmLight;  break;
    case 0x2544: l = ArmLight;  r = ArmHeavy;  u = ArmHeavy;  d = ArmLight;  break;
    case 0x2545: l = ArmHeavy;  r = ArmLight;  u = ArmLight;  d = ArmHeavy;  break;
    case 0x2546: l = ArmLight;  r = ArmHeavy;  u = ArmLight;  d = ArmHeavy;  break;
    case 0x2547: l = ArmHeavy;  r = ArmHeavy;  u = ArmHeavy;  d = ArmLight;  break;
    case 0x2548: l = ArmHeavy;  r = ArmHeavy;  u = ArmLight;  d = ArmHeavy;  break;
    case 0x2549: l = ArmHeavy;  r = ArmLight;  u = ArmHeavy;  d = ArmHeavy;  break;
    case 0x254A: l = ArmLight;  r = ArmHeavy;  u = ArmHeavy;  d = ArmHeavy;  break;
    case 0x254B: l = ArmHeavy;  r = ArmHeavy;  u = ArmHeavy;  d = ArmHeavy;  break;

    // Double and single/double combinations
    case 0x2550: l = ArmDouble; r = ArmDouble; break;
    case 0x2551: u = ArmDouble; d = ArmDouble; break;
    case 0x2552: r = ArmDouble; d = ArmLight;  break;
    case 0x2553: r = ArmLight;  d = ArmDouble; break;
    case 0x2554: r = ArmDouble; d = ArmDouble; break;
    case 0x2555: l = ArmDouble; d = ArmLight;  break;
    case 0x2556: l = ArmLight;  d = ArmDouble; break;
    case 0x2557: l = ArmDouble; d = ArmDouble; break;
    case 0x2558: r = ArmDouble; u = ArmLight;  break;
    case 0x2559: r = ArmLight;  u = ArmDouble; break;
    case 0x255A: r = ArmDouble; u = ArmDouble; break;
    case 0x255B: l = ArmDouble; u = ArmLight;  break;
    case 0x255C: l = ArmLight;  u = ArmDouble; break;
    case 0x255D: l = ArmDouble; u = ArmDouble; break;
    case 0x255E: r = ArmDouble; u = ArmLight;  d = ArmLight;  break;
    case 0x255F: r = ArmLight;  u = ArmDouble; d = ArmDouble; break;
    case 0x2560: r = ArmDouble; u = ArmDouble; d = ArmDouble; break;
    case 0x2561: l = ArmDouble; u = ArmLight;  d = ArmLight;  break;
    case 0x2562: l = ArmLight;  u = ArmDouble; d = ArmDouble; break;
    case 0x2563: l = ArmDouble; u = ArmDouble; d = ArmDouble; break;
    case 0x2564: l = ArmDouble; r = ArmDouble; d = ArmLight;  break;
    case 0x2565: l = ArmLight;  r = ArmLight;  d = ArmDouble; break;
    case 0x2566: l = ArmDouble; r = ArmDouble; d = ArmDouble; break;
    case 0x2567: l = ArmDouble; r = ArmDouble; u = ArmLight;  break;
    case 0x2568: l = ArmLight;  r = ArmLight;  u = ArmDouble; break;
    case 0x2569: l = ArmDouble; r = ArmDouble; u = ArmDouble; break;
    case 0x256A: l = ArmDouble; r = ArmDouble; u = ArmLight;  d = ArmLight;  break;
    case 0x256B: l = ArmLight;  r = ArmLight;  u = ArmDouble; d = ArmDouble; break;
    case 0x256C: l = ArmDouble; r = ArmDouble; u = ArmDouble; d = ArmDouble; break;

    // Half arms and light/heavy transitions
    case 0x2574: l = ArmLight;  break;
    case 0x2575: u = ArmLight;  break;
    case 0x2576: r = ArmLight;  break;
    case 0x2577: d = ArmLight;  break;
    case 0x2578: l = ArmHeavy;  break;
    case 0x2579: u = ArmHeavy;  break;
    case 0x257A: r = ArmHeavy;  break;
    case 0x257B: d = ArmHeavy;  break;
    case 0x257C: l = ArmLight;  r = ArmHeavy;  break;
    case 0x257D: u = ArmLight;  d = ArmHeavy;  break;
    case 0x257E: l = ArmHeavy;  r = ArmLight;  break;
    case 0x257F: u = ArmHeavy;  d = ArmLight;  break;

    default:
        return false;
    }
    out->left = l;
    out->right = r;
    out->up = u;
    out->down = d;
    return true;
}

inline bool drawBlockElement(QPainter *p, char32_t cp, const QRect &cell, const QColor &fg)
{
    const int x = cell.x();
    const int y = cell.y();
    const int w = cell.width();
    const int h = cell.height();
    if(w <= 0 || h <= 0) {
        return false;
    }

    // Upper half block
    if(cp == 0x2580) {
        p->fillRect(x, y, w, (h + 1) / 2, fg);
        return true;
    }
    // Lower 1/8 .. 8/8 blocks (0x2581..0x2588, 0x2588 is full block)
    if(cp >= 0x2581 && cp <= 0x2588) {
        const int eighths = static_cast<int>(cp - 0x2580);
        const int bh = (eighths == 8) ? h : qMax(1, qRound(h * (eighths / 8.0)));
        p->fillRect(x, y + h - bh, w, bh, fg);
        return true;
    }
    // Left 7/8 .. 1/8 blocks (0x2589..0x258F)
    if(cp >= 0x2589 && cp <= 0x258F) {
        const int eighths = 8 - static_cast<int>(cp - 0x2588);
        const int bw = qMax(1, qRound(w * (eighths / 8.0)));
        p->fillRect(x, y, bw, h, fg);
        return true;
    }
    // Right half block
    if(cp == 0x2590) {
        const int lw = w / 2;
        p->fillRect(x + lw, y, w - lw, h, fg);
        return true;
    }
    // Shade blocks: light (25%), medium (50%), dark (75%)
    if(cp >= 0x2591 && cp <= 0x2593) {
        QColor shade = fg;
        const int alphaFactor = (cp == 0x2591) ? 64 : (cp == 0x2592 ? 128 : 192);
        shade.setAlpha((fg.alpha() * alphaFactor) / 255);
        p->fillRect(cell, shade);
        return true;
    }
    // Upper 1/8 block
    if(cp == 0x2594) {
        const int bh = qMax(1, qRound(h / 8.0));
        p->fillRect(x, y, w, bh, fg);
        return true;
    }
    // Right 1/8 block (commonly used for sleek TUI scrollbars / borders)
    if(cp == 0x2595) {
        const int bw = qMax(1, qRound(w / 8.0));
        p->fillRect(x + w - bw, y, bw, h, fg);
        return true;
    }
    // Quadrant blocks (0x2596..0x259F)
    if(cp >= 0x2596 && cp <= 0x259F) {
        // Bitmask: 1=UL, 2=UR, 4=LL, 8=LR
        static const unsigned char kQuadMasks[10] = {
            4,          // 0x2596 LL
            8,          // 0x2597 LR
            1,          // 0x2598 UL
            1 | 4 | 8,  // 0x2599 UL+LL+LR
            1 | 8,      // 0x259A UL+LR
            1 | 2 | 4,  // 0x259B UL+UR+LL
            1 | 2 | 8,  // 0x259C UL+UR+LR
            2,          // 0x259D UR
            2 | 4,      // 0x259E UR+LL
            2 | 4 | 8   // 0x259F UR+LL+LR
        };
        const unsigned char mask = kQuadMasks[cp - 0x2596];
        const int lw = w / 2;
        const int rw = w - lw;
        const int th = h / 2;
        const int bh = h - th;
        if(mask & 1) p->fillRect(x, y, lw, th, fg);
        if(mask & 2) p->fillRect(x + lw, y, rw, th, fg);
        if(mask & 4) p->fillRect(x, y + th, lw, bh, fg);
        if(mask & 8) p->fillRect(x + lw, y + th, rw, bh, fg);
        return true;
    }
    return false;
}

inline bool drawBoxOrBlockGlyph(QPainter *p, char32_t cp, const QRect &cell, const QColor &fg, int baseLineWidth)
{
    if(cp < 0x2500 || cp > 0x259F) {
        return false;
    }
    if(cp >= 0x2580) {
        return drawBlockElement(p, cp, cell, fg);
    }

    const int x = cell.x();
    const int y = cell.y();
    const int w = cell.width();
    const int h = cell.height();
    if(w <= 0 || h <= 0) {
        return false;
    }

    const int thin = qMax(1, baseLineWidth);
    const int thick = qMax(thin + 1, thin * 2);
    const int cx = x + (w - thin) / 2;
    const int cy = y + (h - thin) / 2;
    const int cxH = x + (w - thick) / 2;
    const int cyH = y + (h - thick) / 2;

    // Rounded corners (0x256D..0x2570)
    if(cp >= 0x256D && cp <= 0x2570) {
        // Align rounded arc endpoints with straight box-line centers (cx/cy).
        const qreal midX = cx + thin * 0.5;
        const qreal midY = cy + thin * 0.5;
        const qreal availLeft = midX - x;
        const qreal availRight = (x + w) - midX;
        const qreal availUp = midY - y;
        const qreal availDown = (y + h) - midY;
        const qreal rx = qMax<qreal>(1.0, qMin(availLeft, availRight));
        const qreal ry = qMax<qreal>(1.0, qMin<qreal>(qMin(availUp, availDown), rx * 1.4));
        p->save();
        p->setRenderHint(QPainter::Antialiasing, true);
        QPen pen(fg, thin);
        pen.setCapStyle(Qt::FlatCap);
        p->setPen(pen);
        p->setBrush(Qt::NoBrush);
        if(cp == 0x256D) { // top-left rounded corner (connects right & down)
            p->drawArc(QRectF(midX, midY, rx * 2.0, ry * 2.0), 90 * 16, 90 * 16);
            if(midX + rx < x + w) {
                p->drawLine(QPointF(midX + rx, midY), QPointF(x + w, midY));
            }
            if(midY + ry < y + h) {
                p->drawLine(QPointF(midX, midY + ry), QPointF(midX, y + h));
            }
        } else if(cp == 0x256E) { // top-right rounded corner (connects left & down)
            p->drawArc(QRectF(midX - rx * 2.0, midY, rx * 2.0, ry * 2.0), 0, 90 * 16);
            if(midX - rx > x) {
                p->drawLine(QPointF(x, midY), QPointF(midX - rx, midY));
            }
            if(midY + ry < y + h) {
                p->drawLine(QPointF(midX, midY + ry), QPointF(midX, y + h));
            }
        } else if(cp == 0x256F) { // bottom-right rounded corner (connects left & up)
            p->drawArc(QRectF(midX - rx * 2.0, midY - ry * 2.0, rx * 2.0, ry * 2.0), 270 * 16, 90 * 16);
            if(midX - rx > x) {
                p->drawLine(QPointF(x, midY), QPointF(midX - rx, midY));
            }
            if(midY - ry > y) {
                p->drawLine(QPointF(midX, y), QPointF(midX, midY - ry));
            }
        } else { // 0x2570 bottom-left rounded corner (connects right & up)
            p->drawArc(QRectF(midX, midY - ry * 2.0, rx * 2.0, ry * 2.0), 180 * 16, 90 * 16);
            if(midX + rx < x + w) {
                p->drawLine(QPointF(midX + rx, midY), QPointF(x + w, midY));
            }
            if(midY - ry > y) {
                p->drawLine(QPointF(midX, y), QPointF(midX, midY - ry));
            }
        }
        p->restore();
        return true;
    }

    // Diagonals (0x2571..0x2573)
    if(cp >= 0x2571 && cp <= 0x2573) {
        p->save();
        p->setRenderHint(QPainter::Antialiasing, true);
        p->setPen(QPen(fg, thin));
        if(cp == 0x2571 || cp == 0x2573) {
            p->drawLine(QPointF(x, y + h), QPointF(x + w, y));
        }
        if(cp == 0x2572 || cp == 0x2573) {
            p->drawLine(QPointF(x, y), QPointF(x + w, y + h));
        }
        p->restore();
        return true;
    }

    // Dashed horizontal / vertical lines (0x2504..0x250B, 0x254C..0x254F)
    if((cp >= 0x2504 && cp <= 0x250B) || (cp >= 0x254C && cp <= 0x254F)) {
        bool horiz = false;
        bool heavy = false;
        int segs = 2;
        switch(cp) {
        case 0x2504: horiz = true;  heavy = false; segs = 3; break;
        case 0x2505: horiz = true;  heavy = true;  segs = 3; break;
        case 0x2506: horiz = false; heavy = false; segs = 3; break;
        case 0x2507: horiz = false; heavy = true;  segs = 3; break;
        case 0x2508: horiz = true;  heavy = false; segs = 4; break;
        case 0x2509: horiz = true;  heavy = true;  segs = 4; break;
        case 0x250A: horiz = false; heavy = false; segs = 4; break;
        case 0x250B: horiz = false; heavy = true;  segs = 4; break;
        case 0x254C: horiz = true;  heavy = false; segs = 2; break;
        case 0x254D: horiz = true;  heavy = true;  segs = 2; break;
        case 0x254E: horiz = false; heavy = false; segs = 2; break;
        case 0x254F: horiz = false; heavy = true;  segs = 2; break;
        default: break;
        }
        const int lw = heavy ? thick : thin;
        if(horiz) {
            const int py = heavy ? cyH : cy;
            const qreal step = qreal(w) / segs;
            const int dashW = qMax(1, qRound(step * 0.6));
            for(int i = 0; i < segs; ++i) {
                p->fillRect(x + qRound(i * step), py, dashW, lw, fg);
            }
        } else {
            const int px = heavy ? cxH : cx;
            const qreal step = qreal(h) / segs;
            const int dashH = qMax(1, qRound(step * 0.65));
            for(int i = 0; i < segs; ++i) {
                p->fillRect(px, y + qRound(i * step), lw, dashH, fg);
            }
        }
        return true;
    }

    // Standard single / heavy / double arm box-drawing glyphs
    BoxArms arms;
    if(!lookupBoxArms(cp, &arms)) {
        return false;
    }

    const int gap = qMax(1, thin);
    const int dX1 = qMax(x, cx - gap);
    const int dX2 = qMin(x + w - thin, cx + gap);
    const int dY1 = qMax(y, cy - gap);
    const int dY2 = qMin(y + h - thin, cy + gap);

    const bool hasDoubleV = (arms.up == ArmDouble || arms.down == ArmDouble);
    const bool hasDoubleH = (arms.left == ArmDouble || arms.right == ArmDouble);
    const int vThickCenter = (arms.up == ArmHeavy || arms.down == ArmHeavy) ? thick : thin;
    const int hThickCenter = (arms.left == ArmHeavy || arms.right == ArmHeavy) ? thick : thin;
    const int joinLeft = hasDoubleV ? dX1 : (x + (w - vThickCenter) / 2);
    const int joinRight = hasDoubleV ? (dX2 + thin) : (joinLeft + vThickCenter);
    const int joinTop = hasDoubleH ? dY1 : (y + (h - hThickCenter) / 2);
    const int joinBottom = hasDoubleH ? (dY2 + thin) : (joinTop + hThickCenter);

    // Draw Left arm
    if(arms.left == ArmLight) {
        p->fillRect(x, cy, joinRight - x, thin, fg);
    } else if(arms.left == ArmHeavy) {
        p->fillRect(x, cyH, joinRight - x, thick, fg);
    } else if(arms.left == ArmDouble) {
        const int topEnd = (arms.up == ArmDouble) ? dX1 + thin : joinRight;
        const int botEnd = (arms.down == ArmDouble) ? dX1 + thin : joinRight;
        p->fillRect(x, dY1, qMax(1, topEnd - x), thin, fg);
        p->fillRect(x, dY2, qMax(1, botEnd - x), thin, fg);
    }

    // Draw Right arm
    if(arms.right == ArmLight) {
        p->fillRect(joinLeft, cy, (x + w) - joinLeft, thin, fg);
    } else if(arms.right == ArmHeavy) {
        p->fillRect(joinLeft, cyH, (x + w) - joinLeft, thick, fg);
    } else if(arms.right == ArmDouble) {
        const int topStart = (arms.up == ArmDouble) ? dX2 : joinLeft;
        const int botStart = (arms.down == ArmDouble) ? dX2 : joinLeft;
        p->fillRect(topStart, dY1, qMax(1, (x + w) - topStart), thin, fg);
        p->fillRect(botStart, dY2, qMax(1, (x + w) - botStart), thin, fg);
    }

    // Draw Up arm
    if(arms.up == ArmLight) {
        p->fillRect(cx, y, thin, joinBottom - y, fg);
    } else if(arms.up == ArmHeavy) {
        p->fillRect(cxH, y, thick, joinBottom - y, fg);
    } else if(arms.up == ArmDouble) {
        const int leftEnd = (arms.left == ArmDouble) ? dY1 + thin : joinBottom;
        const int rightEnd = (arms.right == ArmDouble) ? dY1 + thin : joinBottom;
        p->fillRect(dX1, y, thin, qMax(1, leftEnd - y), fg);
        p->fillRect(dX2, y, thin, qMax(1, rightEnd - y), fg);
    }

    // Draw Down arm
    if(arms.down == ArmLight) {
        p->fillRect(cx, joinTop, thin, (y + h) - joinTop, fg);
    } else if(arms.down == ArmHeavy) {
        p->fillRect(cxH, joinTop, thick, (y + h) - joinTop, fg);
    } else if(arms.down == ArmDouble) {
        const int leftStart = (arms.left == ArmDouble) ? dY2 : joinTop;
        const int rightStart = (arms.right == ArmDouble) ? dY2 : joinTop;
        p->fillRect(dX1, leftStart, thin, qMax(1, (y + h) - leftStart), fg);
        p->fillRect(dX2, rightStart, thin, qMax(1, (y + h) - rightStart), fg);
    }

    return true;
}

} // namespace QKxBoxDrawing

#endif // QKXBOXDRAWING_H
