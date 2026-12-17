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

#include "qkxcolorschema.h"

#include <QFile>
#include <QFileInfo>

QKxColorSchema::QKxColorSchema(QObject *parent)
    : QObject(parent)
    , m_foreground(0xe5, 0xe5, 0xe5)
    , m_background(0x00, 0x00, 0x00)
    , m_cursor(0xff, 0xff, 0xff)
{
    populateFallbackPalette();
}

void QKxColorSchema::populateFallbackPalette()
{
    static const QRgb kAnsiFallback[16] = {
        0x000000, 0xcd0000, 0x00cd00, 0xcdcd00, 0x0000ee, 0xcd00cd, 0x00cdcd, 0xe5e5e5,
        0x7f7f7f, 0xff0000, 0x00ff00, 0xffff00, 0x5c5cff, 0xff00ff, 0x00ffff, 0xffffff
    };
    while(m_indexs.length() < 16) {
        m_indexs.append(QColor(kAnsiFallback[m_indexs.length()]));
    }
    if(m_indexs.length() < 256) {
        static const int kCubeLevels[6] = { 0, 95, 135, 175, 215, 255 };
        for(int r = 0; r < 6; r++) {
            for(int g = 0; g < 6; g++) {
                for(int b = 0; b < 6; b++) {
                    if(m_indexs.length() <= 16 + r * 36 + g * 6 + b) {
                        m_indexs.append(QColor(kCubeLevels[r], kCubeLevels[g], kCubeLevels[b]));
                    }
                }
            }
        }
        for(int i = 0; i < 24; i++) {
            int gray = 8 + i * 10;
            if(m_indexs.length() <= 232 + i) {
                m_indexs.append(QColor(gray, gray, gray));
            }
        }
    }
}

QKxColorSchema::~QKxColorSchema()
{

}

QString QKxColorSchema::name() const
{
    return m_name;
}

bool QKxColorSchema::load(const QString &path)
{
    m_pretty.clear();
    m_name.clear();
    m_indexs.clear();

    QFile f(path);
    if(!f.open(QFile::ReadOnly|QFile::Text)) {
        return false;
    }
    while(!f.atEnd()){
        QString line = f.readLine().simplified();
        if(line.startsWith("ColorForeground=")) {
            QString tmp = line.mid(16);
            m_foreground = QColor(tmp);
        }else if(line.startsWith("ColorBackground=")) {
            QString tmp = line.mid(16);
            m_background = QColor(tmp);
        }else if(line.startsWith("ColorCursor=")) {
            QString tmp = line.mid(12);
            m_cursor = QColor(tmp);
        }else if(line.startsWith("ColorPalette=")) {
            QString tmp = line.mid(13);
            QStringList clrs = tmp.split(';', QString::SkipEmptyParts);
            for(int i = 0; i < clrs.length(); i++) {
                QColor c(clrs[i].trimmed());
                if(c.isValid()) {
                    m_indexs.append(c);
                }
            }
        }
    }
    QFileInfo fi(f);
    m_name = fi.fileName();
    m_pretty.clear();
    if(m_indexs.isEmpty()) {
        populateFallbackPalette();
        return false;
    }

    populateFallbackPalette();
    return true;
}

QColor QKxColorSchema::cursor() const
{
    return m_cursor;
}

QColor QKxColorSchema::background() const
{
    return m_background;
}

QColor QKxColorSchema::foreground() const
{
    return m_foreground;
}

QColor QKxColorSchema::bg(const TermColor &clr) const
{
    if(clr.isDefault()) {
        return m_background;
    }
    if(clr.isIndex()) {
        int idx = qBound(0, int(clr.color), m_indexs.length()-1);
        return m_indexs.at(idx);
    }
    return QColor(QRgb(clr.color));
}

QColor QKxColorSchema::fg(const TermColor &clr) const
{
    if(clr.isDefault()) {
        return m_foreground;
    }
    if(clr.isIndex()) {
        int idx = qBound(0, int(clr.color), m_indexs.length() - 1);
        return m_indexs.at(idx);
    }
    return QColor(QRgb(clr.color));
}

QColor QKxColorSchema::index(int i) const
{
    return m_indexs.value(i);
}

QColor QKxColorSchema::pretty(const QColor &clr)
{
    QColor fg = m_pretty.value(clr.rgba());
    if(fg.isValid()) {
        return fg;
    }
    int r, g, b;
    clr.getRgb(&r, &g, &b);
    int gray = (r*299 + g*587 + b*114 + 500) / 1000;
    if(255 - gray < gray) {
        fg = QColor(0, 0, 0);
    }else{
        fg = QColor(255, 255, 255);
    }
    m_pretty.insert(clr.rgba(), fg);
    return fg;
}
