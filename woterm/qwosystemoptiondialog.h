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

#ifndef QWOSYSTEMOPTIONDIALOG_H
#define QWOSYSTEMOPTIONDIALOG_H

#include <QDialog>
#include <QMap>
#include <QList>
#include <QPointer>
#include <QKeySequence>

namespace Ui {
class QWoSystemOptionDialog;
}

class QRadioButton;
class QCheckBox;
class QLabel;
class QKeySequenceEdit;
class QDoubleSpinBox;
class QSpinBox;
class QComboBox;

class QWoSystemOptionDialog : public QDialog
{
    Q_OBJECT

public:
    explicit QWoSystemOptionDialog(QWidget *parent = nullptr);
    ~QWoSystemOptionDialog();
    QString language() const;
    QString skin() const;
private slots:
    void onButtonSaveClicked();
    void onSkinCurrentIndexChanged(const QString& name);
    void onRestoreDefaultShortcuts();
    void onOpenTerminalKeyMapping();
    void onImportCrtButtonBar();
    void onMigrateSessions();
    void onRecoverLegacyGroups();
private:
    Ui::QWoSystemOptionDialog *ui;
    QMap<QString, QString> m_langs;
    QMap<QString, QString> m_skins;
    QString m_lang;
    QString m_result;

    QPointer<QCheckBox> m_chkOutputHighlight;
    QPointer<QCheckBox> m_chkAutoComplete;
    QPointer<QRadioButton> m_radRightClickMenu;
    QPointer<QRadioButton> m_radRightClickPaste;
    QPointer<QRadioButton> m_radTuiPasteMiddleMenu;
    QPointer<QRadioButton> m_radTuiAppPassthrough;
    QPointer<QRadioButton> m_radTuiSinglePasteDoubleApp;
    QPointer<QCheckBox> m_chkAutoCopyOnSelect;
    QPointer<QCheckBox> m_chkConfirmMultiLinePaste;
    QPointer<QCheckBox> m_chkPerTabSidebar;
    QPointer<QCheckBox> m_chkAutoConnectSftp;
    QPointer<QCheckBox> m_chkTabOutputActivity;
    QPointer<QComboBox> m_cmbTabActivityStyle;
    QPointer<QComboBox> m_cmbTabDoubleClickAction;
    QPointer<QCheckBox> m_chkRestoreTabs;
    QPointer<QComboBox> m_cmbAppIcon;
    QPointer<QLabel> m_lblAppIconPreview;
    QPointer<QComboBox> m_cmbUiFontSize;
    QPointer<QDoubleSpinBox> m_spinTabHoverSec;
    QPointer<QSpinBox> m_spinQuickCmdBtnWidth;
    QPointer<QCheckBox> m_chkQuickCmdBtnFixed;
    QMap<QString, QPointer<QKeySequenceEdit>> m_shortcutEdits;
};

#endif // QWOSYSTEMOPTIONDIALOG_H
