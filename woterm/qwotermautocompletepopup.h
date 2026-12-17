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

#include "qwocommandhistory.h"

#include <QFrame>
#include <QPointer>
#include <QRect>
#include <QString>
#include <QList>

class QListWidget;
class QListWidgetItem;
class QLabel;

class QWoTermAutoCompletePopup : public QFrame
{
    Q_OBJECT
public:
    explicit QWoTermAutoCompletePopup(QWidget *parent = nullptr);
    ~QWoTermAutoCompletePopup() override;

    void showSuggestions(const QList<WoCommandSuggestion> &items,
                         const QString &typedPrefix,
                         const QRect &anchorGlobalRect);
    void moveSelection(int delta);
    bool hasExplicitSelection() const;
    void clearExplicitSelection();
    QString currentCommand() const;
    QString typedPrefix() const;

signals:
    void suggestionAccepted(const QString &command, bool execute);

private slots:
    void onItemClicked(QListWidgetItem *item);
    void onItemDoubleClicked(QListWidgetItem *item);

private:
    QPointer<QListWidget> m_list;
    QPointer<QLabel> m_hintLabel;
    QString m_typedPrefix;
    bool m_explicitSelection;
};
