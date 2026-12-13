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

#include "qwoaboutdialog.h"
#include "ui_qwoaboutdialog.h"

#include <QDebug>
#include <QJsonDocument>
#include <QJsonObject>
#include <QDesktopServices>
#include <QUrl>

#include "version.h"
#include "qkxhttpclient.h"
#include "qkxmessagebox.h"
#include "qwoutils.h"
#include "qkxver.h"

QWoAboutDialog::QWoAboutDialog(QWidget *parent) :
    QDialog(parent),
    ui(new Ui::QWoAboutDialog)
{
    Qt::WindowFlags flags = windowFlags();
    setWindowFlags(flags &~Qt::WindowContextHelpButtonHint);
    ui->setupUi(this);


    setWindowTitle(tr("About FOSTerm"));
    ui->label_4->setText(tr("FOSTerm — Open-Source Multi-Protocol Terminal\n"
                            "License: Apache License 2.0 (Open Source)\n"
                            "Origin: Derived from the open-source WoTerm project"));
    ui->label_4->setWordWrap(true);
    ui->verNow->setText(WOTERM_VERSION);
    ui->authorizeLevel->setVisible(false);
    ui->label_3->setVisible(false);
    ui->verLatest->setVisible(false);
    ui->label_2->setVisible(false);
    ui->website->setVisible(false);
    ui->btnVersion->setVisible(false);
    ui->btnOfficeWeb->setVisible(false);
    ui->buildTime->setText(WOTERM_BUILD_TIME);
    setMaximumSize(480, 320);
    setMinimumWidth(380);
    adjustSize();
}

QWoAboutDialog::~QWoAboutDialog()
{
    delete ui;
}

void QWoAboutDialog::onVersionCheck(int code, const QByteArray &body)
{
    QString ver = body.trimmed();
    ui->verLatest->setText(ver);
}

void QWoAboutDialog::onVersionCheckButtonClicked()
{
    QDesktopServices::openUrl(QUrl("http://www.woterm.com"));
}
