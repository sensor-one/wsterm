/*******************************************************************************************
*
* Copyright (C) 2023 Guangzhou AoYiDuo Network Technology Co.,Ltd. All Rights Reserved.
*
* Contact: http://www.aoyiduo.com
*
*   this file is used under the terms of the Apache License, Version 2.0
* more information follow the website: https://www.apache.org/licenses/LICENSE-2.0.txt
*
*******************************************************************************************/

#include "qwosftptreeview.h"

#include <QMimeData>
#include <QFile>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDragLeaveEvent>
#include <QDropEvent>
#include <QFileInfo>
#include <QPainter>
#include <QPaintEvent>

QWoSftpTreeView::QWoSftpTreeView(QWidget *parent)
    : QWoTreeView(parent)
    , m_dragActive(false)
{

}

QWoSftpTreeView::~QWoSftpTreeView()
{

}

bool QWoSftpTreeView::hasValidLocalUrls(const QMimeData *md)
{
    if(md == nullptr || !md->hasUrls()) {
        return false;
    }
    const QList<QUrl> urls = md->urls();
    for(const QUrl &url : urls) {
        if(!url.isLocalFile()) {
            continue;
        }
        QString localFile = url.toLocalFile();
        if(!localFile.isEmpty() && QFileInfo::exists(localFile)) {
            return true;
        }
    }
    return false;
}

void QWoSftpTreeView::setDragActive(bool active)
{
    if(m_dragActive != active) {
        m_dragActive = active;
        if(viewport()) {
            viewport()->update();
        }
    }
}

void QWoSftpTreeView::dragEnterEvent(QDragEnterEvent *de)
{
    if(hasValidLocalUrls(de->mimeData())) {
        de->setDropAction(Qt::CopyAction);
        de->accept();
        setDragActive(true);
        return;
    }
    de->ignore();
}

void QWoSftpTreeView::dragMoveEvent(QDragMoveEvent *ev)
{
    if(hasValidLocalUrls(ev->mimeData())) {
        ev->setDropAction(Qt::CopyAction);
        ev->accept();
        setDragActive(true);
        return;
    }
    ev->ignore();
}

void QWoSftpTreeView::dragLeaveEvent(QDragLeaveEvent *ev)
{
    setDragActive(false);
    QTreeView::dragLeaveEvent(ev);
}

void QWoSftpTreeView::dropEvent(QDropEvent *de)
{
    setDragActive(false);
    const QMimeData *md = de->mimeData();
    if(hasValidLocalUrls(md)) {
        de->setDropAction(Qt::CopyAction);
        de->accept();
        emit dropArrived(md->urls());
    }else{
        de->ignore();
    }
}

void QWoSftpTreeView::paintEvent(QPaintEvent *ev)
{
    QWoTreeView::paintEvent(ev);
    if(m_dragActive && viewport()) {
        QPainter painter(viewport());
        painter.setRenderHint(QPainter::Antialiasing, true);
        QRect rt = viewport()->rect().adjusted(3, 3, -3, -3);
        painter.fillRect(rt, QColor(18, 150, 219, 24));
        QPen pen(QColor(18, 150, 219, 210), 2, Qt::DashLine);
        painter.setPen(pen);
        painter.drawRoundedRect(rt, 4, 4);
    }
}
