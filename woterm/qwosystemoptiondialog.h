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

class QWoSystemOptionDialog : public QDialog
{
    Q_OBJECT

public:
    explicit QWoSystemOptionDialog(QWidget *parent = nullptr);
    ~QWoSystemOptionDialog();
    QString language() const;
    QString skin() const;
    QString appliedOperationMode() const;
private slots:
    void onButtonSaveClicked();
    void onSkinCurrentIndexChanged(const QString& name);
    void onRestoreDefaultShortcuts();
    void onOpenTerminalKeyMapping();
    void onImportCrtButtonBar();
    void onRecoverLegacyGroups();
    void onOperationModeClicked();
private:
    QString selectedOperationMode() const;
    void updateOperationModeDescription(const QString& mode);
    void applyModePresetToUi(const QString& mode);
    void restoreInitialUiSnapshot();
private:
    Ui::QWoSystemOptionDialog *ui;
    QMap<QString, QString> m_langs;
    QMap<QString, QString> m_skins;
    QString m_lang;
    QString m_result;
    QString m_appliedOperationMode;
    QString m_initialOperationMode;
    bool m_modeChangedByUser;
    bool m_initRightClickDirectPaste;
    QString m_initTuiMouseMode;
    bool m_initAutoCopyOnSelect;
    int m_initTabHoverDelayMs;
    QMap<QString, QKeySequence> m_initShortcuts;

    QPointer<QRadioButton> m_radModeDefault;
    QPointer<QRadioButton> m_radModeWindTerm;
    QPointer<QRadioButton> m_radModeSecureCrt;
    QPointer<QLabel> m_lblModeDesc;

    QPointer<QRadioButton> m_radRightClickMenu;
    QPointer<QRadioButton> m_radRightClickPaste;
    QPointer<QRadioButton> m_radTuiPasteMiddleMenu;
    QPointer<QRadioButton> m_radTuiAppPassthrough;
    QPointer<QRadioButton> m_radTuiSinglePasteDoubleApp;
    QPointer<QCheckBox> m_chkAutoCopyOnSelect;
    QPointer<QDoubleSpinBox> m_spinTabHoverSec;
    QMap<QString, QPointer<QKeySequenceEdit>> m_shortcutEdits;
};

#endif // QWOSYSTEMOPTIONDIALOG_H
