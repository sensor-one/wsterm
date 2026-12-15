/*******************************************************************************************
*
* Open-source command dispatch, encoding, and RDP defaults helpers for FOSTerm.
* Licensed under the Apache License, Version 2.0.
*
*******************************************************************************************/

#pragma once

#include <QByteArray>
#include <QList>
#include <QPointer>
#include <QString>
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
