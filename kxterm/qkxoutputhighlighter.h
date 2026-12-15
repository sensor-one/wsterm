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

#ifndef QKXOUTPUTHIGHLIGHTER_H
#define QKXOUTPUTHIGHLIGHTER_H

#include "qkxterm_share.h"
#include "qvtedef.h"

#include <QColor>
#include <QList>
#include <QRegularExpression>
#include <QVector>

class QTERM_EXPORT QKxOutputHighlighter
{
public:
    enum PrecheckFlag {
        PF_None                = 0,
        PF_Digit               = (1 << 0),
        PF_Slash               = (1 << 1),
        PF_Colon               = (1 << 2),
        PF_UrlProto            = (1 << 3),
        PF_DigitOrColon        = (1 << 4),
        PF_DigitOrColonOrDash  = (1 << 5)
    };

    struct Rule {
        QRegularExpression pattern;
        QColor darkFg;
        QColor lightFg;
        bool bold;
        unsigned int precheck;

        Rule() : bold(false), precheck(PF_None) {}
        Rule(const QRegularExpression &re, const QColor &dark, const QColor &light,
             bool isBold = false, unsigned int pre = PF_None)
            : pattern(re), darkFg(dark), lightFg(light), bold(isBold), precheck(pre) {}
    };

    QKxOutputHighlighter();

    static const QKxOutputHighlighter &sharedInstance();

    void highlightLine(TermLine &line, bool darkBackground) const;
    void highlightImage(QList<TermLine> &image, bool darkBackground) const;

    const QVector<Rule> &rules() const { return m_rules; }
    void setRules(const QVector<Rule> &rules) { m_rules = rules; }

private:
    static QVector<Rule> buildDefaultRules();

private:
    QVector<Rule> m_rules;
};

#endif // QKXOUTPUTHIGHLIGHTER_H
