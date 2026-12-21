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

#include "qwotreeview.h"
#include <QApplication>
#include <QMouseEvent>
#include <QPainter>
#include <QPaintEvent>
#include <QtDebug>

QWoTreeView::QWoTreeView(QWidget *parent)
    :QTreeView (parent)
{

}

void QWoTreeView::setGroupDragReorderEnabled(bool on)
{
    m_groupDragEnabled = on;
}

void QWoTreeView::drawRow(QPainter *painter, const QStyleOptionViewItem &options, const QModelIndex &index) const
{
    bool open = options.state & QStyle::State_Open;
    QVariant v = model()->data(index, ROLE_GROUP);
    if(v.isValid()) {
        model()->setData(index, open, ROLE_GROUP_STATE);
    }
    QTreeView::drawRow(painter, options, index);
}

void QWoTreeView::drawBranches(QPainter *painter, const QRect &rect, const QModelIndex &index) const
{
    //QTreeView::drawBranches(painter, rect, index);
}

void QWoTreeView::keyPressEvent(QKeyEvent *e)
{
    if(e->key() == Qt::Key_Up || e->key() == Qt::Key_Down) {
        clearSelection();
        QTreeView::keyPressEvent(e);
        QItemSelectionModel *model = selectionModel();
        QModelIndex idx = currentIndex();
        if(idx.isValid()){            
            model->select(idx, QItemSelectionModel::SelectCurrent|QItemSelectionModel::Rows);
        }
    }else if(e->key() == Qt::Key_Return) {
        emit returnKeyPressed();
    }else{
        QTreeView::keyPressEvent(e);
    }
}

void QWoTreeView::mousePressEvent(QMouseEvent *e)
{
    QTreeView::mousePressEvent(e);
    QItemSelectionModel *model = selectionModel();
    if(e->button() == Qt::LeftButton){
        QModelIndex idx = indexAt(e->pos());
        if(e->modifiers().testFlag(Qt::ControlModifier)) {
            if(idx.isValid()) {
                model->select(idx, QItemSelectionModel::Toggle|QItemSelectionModel::Rows);
                // the follow line must add.
                QTreeView::mouseMoveEvent(e);
            }
        }else{
            model->clearSelection();
            if(idx.isValid()){
                model->select(idx, QItemSelectionModel::SelectCurrent|QItemSelectionModel::Rows);
            }
        }
        m_draggingGroup = false;
        m_dragGroupName.clear();
        m_dropTargetGroup.clear();
        m_dropIndicatorY = -1;
        if(m_groupDragEnabled && e->modifiers() == Qt::NoModifier && idx.isValid()) {
            const QVariant gv = idx.data(ROLE_GROUP);
            if(gv.isValid()) {
                m_dragGroupName = gv.value<GroupInfo>().name;
                m_dragStartPos = e->pos();
            }
        }
    }else{
        QModelIndex idx = indexAt(e->pos());
        if(!idx.isValid()) {
            model->clearSelection();
            return;
        }
        QModelIndexList idxs = selectedIndexes();
        for(int i  = 0; i < idxs.length(); i++) {
            if(idx == idxs.at(i)) {
                return;
            }
        }

        model->clearSelection();
        model->select(idx, QItemSelectionModel::SelectCurrent|QItemSelectionModel::Rows);
    }
}

void QWoTreeView::mouseMoveEvent(QMouseEvent *e)
{
    if(m_groupDragEnabled && !m_dragGroupName.isEmpty() && (e->buttons() & Qt::LeftButton)) {
        if(!m_draggingGroup) {
            if((e->pos() - m_dragStartPos).manhattanLength() < QApplication::startDragDistance()) {
                QTreeView::mouseMoveEvent(e);
                return;
            }
            m_draggingGroup = true;
            viewport()->setCursor(Qt::ClosedHandCursor);
        }
        QModelIndex hit = indexAt(e->pos());
        m_dropTargetGroup.clear();
        m_dropIndicatorY = -1;
        m_dropInsertAfter = false;
        if(hit.isValid()) {
            QModelIndex groupIdx = hit;
            bool hitChild = false;
            while(groupIdx.parent().isValid()) {
                groupIdx = groupIdx.parent();
                hitChild = true;
            }
            const QVariant gv = groupIdx.data(ROLE_GROUP);
            if(gv.isValid()) {
                m_dropTargetGroup = gv.value<GroupInfo>().name;
                const QRect rect = visualRect(hit);
                if(hitChild) {
                    m_dropInsertAfter = true;
                    // Draw indicator at the bottom of the last visible child of this group
                    QModelIndex lastIdx = groupIdx;
                    if(isExpanded(groupIdx) && model() && model()->rowCount(groupIdx) > 0) {
                        lastIdx = model()->index(model()->rowCount(groupIdx) - 1, 0, groupIdx);
                    }
                    m_dropIndicatorY = visualRect(lastIdx).bottom() + 1;
                }else{
                    m_dropInsertAfter = (e->pos().y() > rect.center().y());
                    if(m_dropInsertAfter) {
                        QModelIndex lastIdx = groupIdx;
                        if(isExpanded(groupIdx) && model() && model()->rowCount(groupIdx) > 0) {
                            lastIdx = model()->index(model()->rowCount(groupIdx) - 1, 0, groupIdx);
                        }
                        m_dropIndicatorY = visualRect(lastIdx).bottom() + 1;
                    }else{
                        m_dropIndicatorY = rect.top();
                    }
                }
            }
        }
        viewport()->update();
        e->accept();
        return;
    }
    QTreeView::mouseMoveEvent(e);
}

void QWoTreeView::mouseReleaseEvent(QMouseEvent *e)
{
    if(m_draggingGroup) {
        const QString src = m_dragGroupName;
        const QString dst = m_dropTargetGroup;
        const bool after = m_dropInsertAfter;
        m_draggingGroup = false;
        m_dragGroupName.clear();
        m_dropTargetGroup.clear();
        m_dropIndicatorY = -1;
        viewport()->unsetCursor();
        viewport()->update();
        if(!src.isEmpty() && !dst.isEmpty() && src != dst) {
            emit groupOrderChangeRequested(src, dst, after);
        }
        e->accept();
        return;
    }
    m_dragGroupName.clear();
    QTreeView::mouseReleaseEvent(e);
}

void QWoTreeView::paintEvent(QPaintEvent *e)
{
    QTreeView::paintEvent(e);
    if(m_draggingGroup && m_dropIndicatorY >= 0 && viewport()) {
        QPainter p(viewport());
        p.setRenderHint(QPainter::Antialiasing, true);
        const int y = qBound(1, m_dropIndicatorY, viewport()->height() - 2);
        QPen pen(QColor(QStringLiteral("#f59e0b")), 2);
        p.setPen(pen);
        p.drawLine(8, y, viewport()->width() - 8, y);
        p.setBrush(QColor(QStringLiteral("#f59e0b")));
        p.drawEllipse(QPoint(8, y), 3, 3);
    }
}

void QWoTreeView::currentChanged(const QModelIndex &current, const QModelIndex &previous)
{
    QTreeView::currentChanged(current, previous);
    emit itemChanged(current);
}
