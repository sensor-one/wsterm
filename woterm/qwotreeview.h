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

#ifndef QWOTREEVIEW_H
#define QWOTREEVIEW_H

#include "qwoglobal.h"

#include <QPoint>
#include <QString>
#include <QTreeView>

class QWoTreeView : public QTreeView
{
    Q_OBJECT
public:
    explicit QWoTreeView(QWidget *parent=nullptr);
    void setGroupDragReorderEnabled(bool on);
signals:
    void itemChanged(const QModelIndex& idx);
    void returnKeyPressed();
    void groupOrderChangeRequested(const QString& sourceGroup, const QString& targetGroup, bool insertAfter);
private:
    virtual void drawRow(QPainter *painter,
                         const QStyleOptionViewItem &options,
                         const QModelIndex &index) const;
    virtual void drawBranches(QPainter *painter,
                              const QRect &rect,
                              const QModelIndex &index) const;
protected:
    virtual void keyPressEvent(QKeyEvent *e);
    virtual void mousePressEvent(QMouseEvent *e);
    virtual void mouseMoveEvent(QMouseEvent *e);
    virtual void mouseReleaseEvent(QMouseEvent *e);
    virtual void paintEvent(QPaintEvent *e);
    virtual void currentChanged(const QModelIndex &current, const QModelIndex &previous);
private:
    bool m_groupDragEnabled = false;
    bool m_draggingGroup = false;
    QPoint m_dragStartPos;
    QString m_dragGroupName;
    QString m_dropTargetGroup;
    bool m_dropInsertAfter = false;
    int m_dropIndicatorY = -1;
};

#endif // QWoTreeView_H
