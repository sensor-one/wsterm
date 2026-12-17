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

#include "qwopasswordinput.h"
#include "ui_qwopasswordinput.h"
#include "qwocredentialvault.h"

#include "qkxmessagebox.h"

#include <QHBoxLayout>
#include <QToolButton>

#include <QPainter>
#include <QMouseEvent>
#include <QTimer>
#include <QPixmap>
#include <QGraphicsDropShadowEffect>

QWoPasswordInput::QWoPasswordInput(QWidget *parent)
    : QWoWidget(parent)
    , ui(new Ui::QWoPasswordInput)
    , m_dragPosition(0, 0)
{
    setAttribute(Qt::WA_DeleteOnClose);
    ui->setupUi(this);
    setMinimumWidth(360);

    QPixmap lockPix("../private/skins/black/lock2.png");
    if(!lockPix.isNull()) {
        ui->iconLabel->setPixmap(lockPix.scaled(16, 16, Qt::KeepAspectRatio, Qt::SmoothTransformation));
        ui->iconLabel->setAlignment(Qt::AlignCenter);
    }else{
        ui->iconLabel->setVisible(false);
    }

    QGraphicsDropShadowEffect *shadow = new QGraphicsDropShadowEffect(this);
    shadow->setBlurRadius(24);
    shadow->setOffset(0, 6);
    shadow->setColor(QColor(0, 0, 0, 160));
    setGraphicsEffect(shadow);

    QObject::connect(ui->visible, SIGNAL(clicked(bool)), this, SLOT(onPasswordVisible(bool)));
    QObject::connect(ui->btnFinish, SIGNAL(clicked()), this, SLOT(onClose()));
    QObject::connect(ui->password, SIGNAL(returnPressed()), this, SLOT(onClose()));

    // Place a compact saved-password picker right beside the password input
    const int pwdIdx = ui->verticalLayout_2->indexOf(ui->password);
    if(pwdIdx >= 0) {
        ui->verticalLayout_2->removeWidget(ui->password);
        QHBoxLayout *pwdRow = new QHBoxLayout();
        pwdRow->setContentsMargins(0, 0, 0, 0);
        pwdRow->setSpacing(4);
        QToolButton *btnPwdPick = QWoCredentialVault::createPasswordPickerButton(ui->password, this, nullptr);
        btnPwdPick->setFixedSize(28, 32);
        pwdRow->addWidget(ui->password, 1);
        pwdRow->addWidget(btnPwdPick);
        ui->verticalLayout_2->insertLayout(pwdIdx, pwdRow);
    }

    ui->save->setCursor(Qt::PointingHandCursor);
    ui->visible->setCursor(Qt::PointingHandCursor);
    ui->btnFinish->setCursor(Qt::PointingHandCursor);
    ui->password->setFocusPolicy(Qt::StrongFocus);
    ui->password->setFocus();
    QFont ft = ui->title->font();
    ft.setBold(true);
    ui->title->setFont(ft);
    ui->title->setAlignment(Qt::AlignVCenter | Qt::AlignLeft);
    adjustSize();
}

QWoPasswordInput::~QWoPasswordInput()
{
    delete ui;
}

void QWoPasswordInput::reset(const QString &title, const QString &prompt, bool echo)
{
    ui->title->setText(title);
    ui->tip->setText(prompt.trimmed());
    ui->save->setChecked(false);
    ui->save->setVisible(!echo);
    ui->visible->setVisible(!echo);
    ui->visible->setChecked(echo);
    ui->password->clear();
    ui->password->setPlaceholderText(echo ? tr("Enter response...") : tr("Enter password..."));
    ui->password->setEchoMode(echo ? QLineEdit::Normal : QLineEdit::Password);
    QTimer::singleShot(0, ui->password, SLOT(setFocus()));
}

void QWoPasswordInput::onPasswordVisible(bool checked)
{
    ui->password->setEchoMode(checked ? QLineEdit::Normal : QLineEdit::Password);
}

void QWoPasswordInput::onClose()
{
    QString pass = ui->password->text();
    if(pass.isEmpty()) {
        QMessageBox::StandardButton btn = QKxMessageBox::warning(this, tr("Tip"), tr("The Password is Empty, continue to finish?"), QMessageBox::Ok|QMessageBox::No);
        if(btn == QMessageBox::No) {
            return ;
        }
    }
    hide();
    emit result(pass, ui->save->isChecked());
}

void QWoPasswordInput::showEvent(QShowEvent *e)
{
    QWoWidget::showEvent(e);
    // Raise once on show instead of polling raise() every 100ms so background or sibling dialogs do not fight over Z-order.
    QTimer::singleShot(0, this, SLOT(raise()));
}

void QWoPasswordInput::hideEvent(QHideEvent *event)
{
    QWoWidget::hideEvent(event);
    if(m_timer) {
        m_timer->stop();
    }
}

void QWoPasswordInput::mouseMoveEvent(QMouseEvent *event)
{
    if (event->buttons() & Qt::LeftButton) {
        move(event->globalPos() - m_dragPosition);
        event->accept();
    }
}

void QWoPasswordInput::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton) {
        m_dragPosition = event->globalPos() - frameGeometry().topLeft();
        event->accept();
    }
}
