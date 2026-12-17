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

#include "qwocredentialvault.h"
#include "qwosetting.h"
#include "qkxcipher.h"
#include "qkxmessagebox.h"

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLibrary>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPointer>
#include <QPushButton>
#include <QRandomGenerator>
#include <QTabWidget>
#include <QToolButton>
#include <QUuid>
#include <QVBoxLayout>
#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#include <wincrypt.h>
#endif

namespace {

static const char *kCredUsernamesKey    = "credentials/usernames";
static const char *kCredDefaultUserKey  = "credentials/defaultUsername";
static const char *kCredPasswordsKey    = "credentials/passwords";
static const char *kCredCombosKey       = "credentials/combos";

QByteArray deriveLocalVaultKey()
{
    QByteArray seed("fosterm-cred-vault-v1:");
    seed.append(QWoSetting::uuid());
    return QCryptographicHash::hash(seed, QCryptographicHash::Sha256);
}

QString protectVaultPayload(const QString &plainJson)
{
    if(plainJson.isEmpty()) {
        return QString();
    }
    const QByteArray plain = plainJson.toUtf8();

#ifdef Q_OS_WIN
    QLibrary crypt32(QStringLiteral("crypt32"));
    typedef BOOL (WINAPI *CryptProtectDataFn)(
        DATA_BLOB*, LPCWSTR, DATA_BLOB*, PVOID, CRYPTPROTECT_PROMPTSTRUCT*, DWORD, DATA_BLOB*);
    if(CryptProtectDataFn fn = reinterpret_cast<CryptProtectDataFn>(crypt32.resolve("CryptProtectData"))) {
        DATA_BLOB inBlob;
        inBlob.pbData = reinterpret_cast<BYTE*>(const_cast<char*>(plain.constData()));
        inBlob.cbData = static_cast<DWORD>(plain.size());
        DATA_BLOB outBlob;
        outBlob.pbData = nullptr;
        outBlob.cbData = 0;
        if(fn(&inBlob, L"FOSTermCredentialVault", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &outBlob)
           && outBlob.pbData != nullptr && outBlob.cbData > 0) {
            const QByteArray enc(reinterpret_cast<const char*>(outBlob.pbData), static_cast<int>(outBlob.cbData));
            ::LocalFree(outBlob.pbData);
            return QStringLiteral("dpapi:") + QString::fromLatin1(enc.toBase64());
        }
    }
#endif

    // Cross-platform fallback: AES-256-CBC with random 16-byte IV + machine-local key
    QByteArray iv(16, '\0');
    for(int i = 0; i < 16; i += 4) {
        const quint32 r = QRandomGenerator::global()->generate();
        iv[i]     = static_cast<char>((r >> 24) & 0xFF);
        iv[i + 1] = static_cast<char>((r >> 16) & 0xFF);
        iv[i + 2] = static_cast<char>((r >> 8) & 0xFF);
        iv[i + 3] = static_cast<char>(r & 0xFF);
    }
    const QByteArray padded = QKxCipher::pkcs7Padding(plain, 16);
    QByteArray cipher;
    if(QKxCipher::aesCbcEncrypt(padded, cipher, deriveLocalVaultKey(), iv, true) && !cipher.isEmpty()) {
        return QStringLiteral("aescbc:") + QString::fromLatin1((iv + cipher).toBase64());
    }
    return plainJson;
}

QString unprotectVaultPayload(const QString &stored)
{
    if(stored.isEmpty()) {
        return QString();
    }
    if(stored.startsWith(QStringLiteral("dpapi:"))) {
#ifdef Q_OS_WIN
        const QByteArray enc = QByteArray::fromBase64(stored.mid(6).toLatin1());
        if(enc.isEmpty()) {
            return QString();
        }
        QLibrary crypt32(QStringLiteral("crypt32"));
        typedef BOOL (WINAPI *CryptUnprotectDataFn)(
            DATA_BLOB*, LPWSTR*, DATA_BLOB*, PVOID, CRYPTPROTECT_PROMPTSTRUCT*, DWORD, DATA_BLOB*);
        if(CryptUnprotectDataFn fn = reinterpret_cast<CryptUnprotectDataFn>(crypt32.resolve("CryptUnprotectData"))) {
            DATA_BLOB inBlob;
            inBlob.pbData = reinterpret_cast<BYTE*>(const_cast<char*>(enc.constData()));
            inBlob.cbData = static_cast<DWORD>(enc.size());
            DATA_BLOB outBlob;
            outBlob.pbData = nullptr;
            outBlob.cbData = 0;
            if(fn(&inBlob, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &outBlob)
               && outBlob.pbData != nullptr) {
                const QByteArray plain(reinterpret_cast<const char*>(outBlob.pbData), static_cast<int>(outBlob.cbData));
                ::LocalFree(outBlob.pbData);
                return QString::fromUtf8(plain);
            }
        }
#endif
        return QString();
    }
    if(stored.startsWith(QStringLiteral("aescbc:"))) {
        const QByteArray raw = QByteArray::fromBase64(stored.mid(7).toLatin1());
        if(raw.size() <= 16) {
            return QString();
        }
        const QByteArray iv = raw.left(16);
        const QByteArray cipher = raw.mid(16);
        QByteArray padded;
        if(QKxCipher::aesCbcEncrypt(cipher, padded, deriveLocalVaultKey(), iv, false)) {
            return QString::fromUtf8(QKxCipher::pkcs7UnPadding(padded));
        }
        return QString();
    }
    // Legacy plaintext JSON compatibility (auto-upgraded to encrypted on next save)
    return stored;
}

inline QString trVault(const char *s)
{
    return QCoreApplication::translate("QWoCredentialVault", s);
}

inline QString starPrefix()
{
    return QString::fromUtf8("\xE2\x98\x85 ");
}

inline QString escapeMenuText(const QString &s)
{
    QString out = s;
    out.replace(QLatin1Char('&'), QStringLiteral("&&"));
    return out;
}

bool showComboEditDialog(QWidget *parent, WoSavedAccountCombo *item, bool isNew)
{
    QDialog dlg(parent);
    dlg.setWindowFlags(dlg.windowFlags() & ~Qt::WindowContextHelpButtonHint);
    dlg.setWindowTitle(isNew ? trVault("Add Account Combo") : trVault("Edit Account Combo"));
    dlg.setMinimumWidth(360);

    QVBoxLayout *root = new QVBoxLayout(&dlg);
    QFormLayout *form = new QFormLayout();
    QLineEdit *edLabel = new QLineEdit(item->label, &dlg);
    edLabel->setPlaceholderText(trVault("Optional label (e.g. Intranet Prod)"));
    QLineEdit *edUser = new QLineEdit(item->username, &dlg);
    edUser->setPlaceholderText(trVault("e.g. root"));
    QLineEdit *edPass = new QLineEdit(item->password, &dlg);
    edPass->setEchoMode(QLineEdit::Password);
    QCheckBox *chkShow = new QCheckBox(trVault("Show password"), &dlg);
    QObject::connect(chkShow, &QCheckBox::toggled, edPass, [edPass](bool on) {
        edPass->setEchoMode(on ? QLineEdit::Normal : QLineEdit::Password);
    });
    QCheckBox *chkDefault = new QCheckBox(trVault("Set as default for New Session"), &dlg);
    chkDefault->setChecked(item->isDefault);

    form->addRow(trVault("Label:"), edLabel);
    form->addRow(trVault("Username:"), edUser);
    form->addRow(trVault("Password:"), edPass);
    form->addRow(QString(), chkShow);
    form->addRow(QString(), chkDefault);
    root->addLayout(form);

    QHBoxLayout *btnRow = new QHBoxLayout();
    btnRow->addStretch(1);
    QPushButton *btnOk = new QPushButton(trVault("Save"), &dlg);
    QPushButton *btnCancel = new QPushButton(trVault("Cancel"), &dlg);
    btnCancel->setAutoDefault(false);
    btnCancel->setDefault(false);
    btnOk->setAutoDefault(true);
    btnOk->setDefault(true);
    btnRow->addWidget(btnOk);
    btnRow->addWidget(btnCancel);
    root->addLayout(btnRow);

    QObject::connect(btnCancel, &QPushButton::clicked, &dlg, &QDialog::reject);
    QObject::connect(btnOk, &QPushButton::clicked, &dlg, [&]() {
        if(edUser->text().trimmed().isEmpty() && edPass->text().isEmpty()) {
            QKxMessageBox::warning(&dlg, trVault("Warning"), trVault("Please enter at least a username or password."));
            return;
        }
        item->label = edLabel->text().trimmed();
        item->username = edUser->text().trimmed();
        item->password = edPass->text();
        item->isDefault = chkDefault->isChecked();
        dlg.accept();
    });

    if(isNew && item->username.isEmpty()) {
        edUser->setText(QStringLiteral("root"));
    }
    edLabel->setFocus();
    return dlg.exec() == QDialog::Accepted;
}

bool showPasswordEditDialog(QWidget *parent, WoSavedPassword *item, bool isNew)
{
    QDialog dlg(parent);
    dlg.setWindowFlags(dlg.windowFlags() & ~Qt::WindowContextHelpButtonHint);
    dlg.setWindowTitle(isNew ? trVault("Add Saved Password") : trVault("Edit Saved Password"));
    dlg.setMinimumWidth(360);

    QVBoxLayout *root = new QVBoxLayout(&dlg);
    QFormLayout *form = new QFormLayout();
    QLineEdit *edLabel = new QLineEdit(item->label, &dlg);
    edLabel->setPlaceholderText(trVault("Optional label (e.g. Intranet Common)"));
    QLineEdit *edPass = new QLineEdit(item->password, &dlg);
    edPass->setEchoMode(QLineEdit::Password);
    QCheckBox *chkShow = new QCheckBox(trVault("Show password"), &dlg);
    QObject::connect(chkShow, &QCheckBox::toggled, edPass, [edPass](bool on) {
        edPass->setEchoMode(on ? QLineEdit::Normal : QLineEdit::Password);
    });
    QCheckBox *chkDefault = new QCheckBox(trVault("Set as default for New Session"), &dlg);
    chkDefault->setChecked(item->isDefault);

    form->addRow(trVault("Label:"), edLabel);
    form->addRow(trVault("Password:"), edPass);
    form->addRow(QString(), chkShow);
    form->addRow(QString(), chkDefault);
    root->addLayout(form);

    QHBoxLayout *btnRow = new QHBoxLayout();
    btnRow->addStretch(1);
    QPushButton *btnOk = new QPushButton(trVault("Save"), &dlg);
    QPushButton *btnCancel = new QPushButton(trVault("Cancel"), &dlg);
    btnCancel->setAutoDefault(false);
    btnCancel->setDefault(false);
    btnOk->setAutoDefault(true);
    btnOk->setDefault(true);
    btnRow->addWidget(btnOk);
    btnRow->addWidget(btnCancel);
    root->addLayout(btnRow);

    QObject::connect(btnCancel, &QPushButton::clicked, &dlg, &QDialog::reject);
    QObject::connect(btnOk, &QPushButton::clicked, &dlg, [&]() {
        if(edPass->text().isEmpty()) {
            QKxMessageBox::warning(&dlg, trVault("Warning"), trVault("Password cannot be empty."));
            return;
        }
        item->label = edLabel->text().trimmed();
        item->password = edPass->text();
        item->isDefault = chkDefault->isChecked();
        dlg.accept();
    });

    edLabel->setFocus();
    return dlg.exec() == QDialog::Accepted;
}

} // namespace

QStringList QWoCredentialVault::savedUsernames()
{
    QStringList raw = QWoSetting::value(kCredUsernamesKey).toStringList();
    return WoCredentialVaultUtil::normalizeUsernames(raw);
}

QString QWoCredentialVault::defaultUsername()
{
    return QWoSetting::value(kCredDefaultUserKey).toString().trimmed();
}

void QWoCredentialVault::setDefaultUsername(const QString &username)
{
    const QString u = username.trimmed();
    QWoSetting::setValue(kCredDefaultUserKey, u);
    if(!u.isEmpty()) {
        recordUsername(u);
    }
}

void QWoCredentialVault::recordUsername(const QString &username)
{
    const QString u = username.trimmed();
    if(u.isEmpty()) {
        return;
    }
    QStringList list = savedUsernames();
    list.removeAll(u);
    list.prepend(u);
    QWoSetting::setValue(kCredUsernamesKey, WoCredentialVaultUtil::normalizeUsernames(list));
}

void QWoCredentialVault::removeUsername(const QString &username)
{
    const QString u = username.trimmed();
    if(u.isEmpty() || u == QLatin1String("root")) {
        return;
    }
    QStringList list = savedUsernames();
    list.removeAll(u);
    QWoSetting::setValue(kCredUsernamesKey, WoCredentialVaultUtil::normalizeUsernames(list));
    if(defaultUsername() == u) {
        QWoSetting::setValue(kCredDefaultUserKey, QString());
    }
}

QList<WoSavedPassword> QWoCredentialVault::savedPasswords()
{
    const QString json = unprotectVaultPayload(QWoSetting::value(kCredPasswordsKey).toString());
    return WoCredentialVaultUtil::deserializePasswords(json);
}

void QWoCredentialVault::savePasswords(const QList<WoSavedPassword> &list)
{
    const QString json = WoCredentialVaultUtil::serializePasswords(list);
    QWoSetting::setValue(kCredPasswordsKey, protectVaultPayload(json));
}

void QWoCredentialVault::addSavedPassword(const QString &label, const QString &password, bool asDefault)
{
    if(password.isEmpty()) {
        return;
    }
    QList<WoSavedPassword> list = savedPasswords();
    if(asDefault) {
        for(int i = 0; i < list.size(); ++i) {
            list[i].isDefault = false;
        }
    }
    WoSavedPassword item;
    item.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    item.label = label.trimmed();
    item.password = password;
    item.isDefault = asDefault;
    list.prepend(item);
    savePasswords(list);
}

void QWoCredentialVault::setDefaultPasswordId(const QString &id)
{
    QList<WoSavedPassword> list = savedPasswords();
    for(int i = 0; i < list.size(); ++i) {
        list[i].isDefault = (!id.isEmpty() && list.at(i).id == id);
    }
    savePasswords(list);
}

QList<WoSavedAccountCombo> QWoCredentialVault::savedCombos()
{
    const QString json = unprotectVaultPayload(QWoSetting::value(kCredCombosKey).toString());
    return WoCredentialVaultUtil::deserializeCombos(json);
}

void QWoCredentialVault::saveCombos(const QList<WoSavedAccountCombo> &list)
{
    const QString json = WoCredentialVaultUtil::serializeCombos(list);
    QWoSetting::setValue(kCredCombosKey, protectVaultPayload(json));
}

void QWoCredentialVault::addSavedCombo(const QString &label, const QString &username, const QString &password, bool asDefault)
{
    if(username.trimmed().isEmpty() && password.isEmpty()) {
        return;
    }
    QList<WoSavedAccountCombo> list = savedCombos();
    if(asDefault) {
        for(int i = 0; i < list.size(); ++i) {
            list[i].isDefault = false;
        }
    }
    WoSavedAccountCombo item;
    item.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    item.label = label.trimmed();
    item.username = username.trimmed();
    item.password = password;
    item.isDefault = asDefault;
    list.prepend(item);
    saveCombos(list);
    if(!item.username.isEmpty()) {
        recordUsername(item.username);
    }
}

void QWoCredentialVault::setDefaultComboId(const QString &id)
{
    QList<WoSavedAccountCombo> list = savedCombos();
    for(int i = 0; i < list.size(); ++i) {
        list[i].isDefault = (!id.isEmpty() && list.at(i).id == id);
    }
    saveCombos(list);
}

void QWoCredentialVault::applyNewSessionDefaults(QLineEdit *userEdit, QLineEdit *passEdit)
{
    QString defUser;
    QString defPass;
    WoCredentialVaultUtil::resolveNewSessionDefaults(
        defaultUsername(), savedPasswords(), savedCombos(), &defUser, &defPass);
    if(userEdit && userEdit->text().trimmed().isEmpty() && !defUser.isEmpty()) {
        userEdit->setText(defUser);
    }
    if(passEdit && passEdit->text().isEmpty() && !defPass.isEmpty()) {
        passEdit->setText(defPass);
    }
}

QToolButton *QWoCredentialVault::createUsernamePickerButton(QLineEdit *userEdit, QWidget *parent)
{
    QToolButton *btn = new QToolButton(parent);
    btn->setText(QString::fromUtf8("\xE2\x96\xBE"));
    btn->setToolTip(trVault("Select or save common username"));
    btn->setPopupMode(QToolButton::InstantPopup);
    btn->setCursor(Qt::PointingHandCursor);
    btn->setFixedSize(26, 24);
    btn->setFocusPolicy(Qt::NoFocus);

    QMenu *menu = new QMenu(btn);
    btn->setMenu(menu);

    QPointer<QLineEdit> pEdit(userEdit);
    QObject::connect(menu, &QMenu::aboutToShow, menu, [menu, pEdit]() {
        menu->clear();
        const QStringList users = savedUsernames();
        const QString defUser = defaultUsername();
        for(int i = 0; i < users.size(); ++i) {
            const QString u = users.at(i);
            const QString txt = (u == defUser) ? (starPrefix() + escapeMenuText(u)) : escapeMenuText(u);
            QAction *act = menu->addAction(txt);
            QObject::connect(act, &QAction::triggered, menu, [pEdit, u]() {
                if(pEdit) {
                    pEdit->setText(u);
                    pEdit->setFocus();
                }
            });
        }

        menu->addSeparator();
        const QString curText = pEdit ? pEdit->text().trimmed() : QString();
        QAction *actSaveCur = menu->addAction(trVault("Save Current Username"));
        actSaveCur->setEnabled(!curText.isEmpty());
        QObject::connect(actSaveCur, &QAction::triggered, menu, [curText]() {
            recordUsername(curText);
        });

        QAction *actSetDef = menu->addAction(
            curText.isEmpty() ? trVault("Set Current as Default")
                              : trVault("Set '%1' as Default").arg(escapeMenuText(curText)));
        actSetDef->setEnabled(!curText.isEmpty());
        QObject::connect(actSetDef, &QAction::triggered, menu, [curText]() {
            setDefaultUsername(curText);
        });

        if(!defUser.isEmpty()) {
            QAction *actClrDef = menu->addAction(trVault("Clear Default Username"));
            QObject::connect(actClrDef, &QAction::triggered, menu, []() {
                setDefaultUsername(QString());
            });
        }

        // Allow removing custom saved usernames (keep built-in "root")
        QStringList removable;
        for(int i = 0; i < users.size(); ++i) {
            if(users.at(i) != QLatin1String("root")) {
                removable.append(users.at(i));
            }
        }
        if(!removable.isEmpty()) {
            QMenu *rmMenu = menu->addMenu(trVault("Remove Username"));
            for(int i = 0; i < removable.size(); ++i) {
                const QString u = removable.at(i);
                QAction *ra = rmMenu->addAction(escapeMenuText(u));
                QObject::connect(ra, &QAction::triggered, menu, [u]() {
                    removeUsername(u);
                });
            }
        }
    });

    return btn;
}

QToolButton *QWoCredentialVault::createComboPickerButton(QLineEdit *userEdit, QLineEdit *passEdit, QWidget *parent, QComboBox *authCombo)
{
    QToolButton *btn = new QToolButton(parent);
    btn->setText(trVault("Accounts") + QString::fromUtf8(" \xE2\x96\xBE"));
    btn->setToolTip(trVault("Select saved account combo (auto-fills username and password)"));
    btn->setPopupMode(QToolButton::InstantPopup);
    btn->setCursor(Qt::PointingHandCursor);
    btn->setFixedHeight(24);
    btn->setFocusPolicy(Qt::NoFocus);

    QMenu *menu = new QMenu(btn);
    btn->setMenu(menu);

    QPointer<QLineEdit> pUser(userEdit);
    QPointer<QLineEdit> pPass(passEdit);
    QPointer<QComboBox> pAuth(authCombo);
    QPointer<QWidget> pParent(parent);

    QObject::connect(menu, &QMenu::aboutToShow, menu, [menu, pUser, pPass, pAuth, pParent]() {
        menu->clear();
        const QList<WoSavedAccountCombo> combos = savedCombos();
        if(combos.isEmpty()) {
            QAction *emptyAct = menu->addAction(trVault("No saved account combos yet"));
            emptyAct->setEnabled(false);
        }else{
            for(int i = 0; i < combos.size(); ++i) {
                const WoSavedAccountCombo c = combos.at(i);
                QString txt = escapeMenuText(WoCredentialVaultUtil::formatComboDisplay(c));
                if(c.isDefault) {
                    txt.prepend(starPrefix());
                }
                QAction *act = menu->addAction(txt);
                QObject::connect(act, &QAction::triggered, menu, [pUser, pPass, pAuth, c]() {
                    if(pAuth && !c.password.isEmpty() && pAuth->count() > 1) {
                        pAuth->setCurrentIndex(1);
                    }
                    if(pUser && !c.username.isEmpty()) {
                        pUser->setText(c.username);
                    }
                    if(pPass) {
                        pPass->setText(c.password);
                        pPass->setFocus();
                    }
                });
            }
        }

        menu->addSeparator();
        const QString curUser = pUser ? pUser->text().trimmed() : QString();
        const QString curPass = pPass ? pPass->text() : QString();
        QAction *actSaveCombo = menu->addAction(trVault("Save Current User + Password Combo..."));
        actSaveCombo->setEnabled(!curUser.isEmpty() || !curPass.isEmpty());
        QObject::connect(actSaveCombo, &QAction::triggered, menu, [pParent, curUser, curPass]() {
            WoSavedAccountCombo item;
            item.username = curUser;
            item.password = curPass;
            if(showComboEditDialog(pParent, &item, true)) {
                addSavedCombo(item.label, item.username, item.password, item.isDefault);
            }
        });

        QAction *actManage = menu->addAction(trVault("Manage Saved Passwords & Combos..."));
        QObject::connect(actManage, &QAction::triggered, menu, [pParent]() {
            openManagerDialog(pParent);
        });
    });

    return btn;
}

QToolButton *QWoCredentialVault::createPasswordPickerButton(QLineEdit *passEdit, QWidget *parent, bool includeComboPasswords)
{
    QToolButton *btn = new QToolButton(parent);
    btn->setText(QString::fromUtf8("\xE2\x96\xBE"));
    btn->setToolTip(trVault("Select or save common password"));
    btn->setPopupMode(QToolButton::InstantPopup);
    btn->setCursor(Qt::PointingHandCursor);
    btn->setFixedSize(26, 24);
    btn->setFocusPolicy(Qt::NoFocus);

    QMenu *menu = new QMenu(btn);
    btn->setMenu(menu);

    QPointer<QLineEdit> pPass(passEdit);
    QPointer<QWidget> pParent(parent);

    QObject::connect(menu, &QMenu::aboutToShow, menu, [menu, pPass, pParent, includeComboPasswords]() {
        menu->clear();
        const QList<WoSavedAccountCombo> combos = includeComboPasswords ? savedCombos() : QList<WoSavedAccountCombo>();
        const QList<WoSavedPassword> passwords = savedPasswords();

        if(includeComboPasswords && !combos.isEmpty()) {
            QAction *hdr = menu->addAction(trVault("-- Passwords from Account Combos --"));
            hdr->setEnabled(false);
            for(int i = 0; i < combos.size(); ++i) {
                const WoSavedAccountCombo c = combos.at(i);
                if(c.password.isEmpty()) {
                    continue;
                }
                QString txt = escapeMenuText(WoCredentialVaultUtil::formatComboDisplay(c));
                if(c.isDefault) {
                    txt.prepend(starPrefix());
                }
                QAction *act = menu->addAction(txt);
                QObject::connect(act, &QAction::triggered, menu, [pPass, c]() {
                    if(pPass) {
                        pPass->setText(c.password);
                        pPass->setFocus();
                    }
                });
            }
        }

        if(!passwords.isEmpty()) {
            if(includeComboPasswords && !combos.isEmpty()) {
                menu->addSeparator();
                QAction *hdr = menu->addAction(trVault("-- Saved Passwords --"));
                hdr->setEnabled(false);
            }
            for(int i = 0; i < passwords.size(); ++i) {
                const WoSavedPassword p = passwords.at(i);
                QString txt = escapeMenuText(WoCredentialVaultUtil::formatPasswordDisplay(p));
                if(p.isDefault) {
                    txt.prepend(starPrefix());
                }
                QAction *act = menu->addAction(txt);
                QObject::connect(act, &QAction::triggered, menu, [pPass, p]() {
                    if(pPass) {
                        pPass->setText(p.password);
                        pPass->setFocus();
                    }
                });
            }
        }

        if((!includeComboPasswords || combos.isEmpty()) && passwords.isEmpty()) {
            QAction *emptyAct = menu->addAction(trVault("No saved passwords yet"));
            emptyAct->setEnabled(false);
        }

        menu->addSeparator();
        const QString curPass = pPass ? pPass->text() : QString();

        QAction *actSavePass = menu->addAction(trVault("Save Current Password..."));
        actSavePass->setEnabled(!curPass.isEmpty());
        QObject::connect(actSavePass, &QAction::triggered, menu, [pParent, curPass]() {
            WoSavedPassword item;
            item.password = curPass;
            if(showPasswordEditDialog(pParent, &item, true)) {
                addSavedPassword(item.label, item.password, item.isDefault);
            }
        });

        QAction *actManage = menu->addAction(trVault("Manage Saved Passwords & Combos..."));
        QObject::connect(actManage, &QAction::triggered, menu, [pParent]() {
            openManagerDialog(pParent);
        });
    });

    return btn;
}

void QWoCredentialVault::openManagerDialog(QWidget *parent)
{
    QDialog dlg(parent);
    dlg.setWindowFlags(dlg.windowFlags() & ~Qt::WindowContextHelpButtonHint);
    dlg.setWindowTitle(trVault("Manage Saved Passwords & Account Combos"));
    dlg.resize(480, 380);

    QVBoxLayout *root = new QVBoxLayout(&dlg);
    QTabWidget *tabs = new QTabWidget(&dlg);

    // Tab 1: Account Combos (Username + Password)
    QWidget *tabCombos = new QWidget(tabs);
    QVBoxLayout *cLay = new QVBoxLayout(tabCombos);
    QListWidget *comboList = new QListWidget(tabCombos);
    cLay->addWidget(comboList, 1);

    auto reloadCombos = [comboList]() {
        comboList->clear();
        const QList<WoSavedAccountCombo> items = savedCombos();
        for(int i = 0; i < items.size(); ++i) {
            const WoSavedAccountCombo &c = items.at(i);
            QString txt = WoCredentialVaultUtil::formatComboDisplay(c);
            if(c.isDefault) {
                txt.prepend(starPrefix());
            }
            QListWidgetItem *li = new QListWidgetItem(txt, comboList);
            li->setData(Qt::UserRole, c.id);
        }
    };

    QHBoxLayout *cBtnRow = new QHBoxLayout();
    QPushButton *cAdd = new QPushButton(trVault("Add..."), tabCombos);
    QPushButton *cEdit = new QPushButton(trVault("Edit..."), tabCombos);
    QPushButton *cDef = new QPushButton(trVault("Toggle Default"), tabCombos);
    QPushButton *cDel = new QPushButton(trVault("Delete"), tabCombos);
    cBtnRow->addWidget(cAdd);
    cBtnRow->addWidget(cEdit);
    cBtnRow->addWidget(cDef);
    cBtnRow->addWidget(cDel);
    cBtnRow->addStretch(1);
    cLay->addLayout(cBtnRow);

    QObject::connect(cAdd, &QPushButton::clicked, &dlg, [&]() {
        WoSavedAccountCombo item;
        if(showComboEditDialog(&dlg, &item, true)) {
            addSavedCombo(item.label, item.username, item.password, item.isDefault);
            reloadCombos();
        }
    });
    QObject::connect(cEdit, &QPushButton::clicked, &dlg, [&]() {
        QListWidgetItem *cur = comboList->currentItem();
        if(!cur) {
            return;
        }
        const QString id = cur->data(Qt::UserRole).toString();
        QList<WoSavedAccountCombo> list = savedCombos();
        for(int i = 0; i < list.size(); ++i) {
            if(list.at(i).id == id) {
                WoSavedAccountCombo item = list.at(i);
                if(showComboEditDialog(&dlg, &item, false)) {
                    if(item.isDefault) {
                        for(int j = 0; j < list.size(); ++j) {
                            list[j].isDefault = false;
                        }
                    }
                    list[i] = item;
                    saveCombos(list);
                    reloadCombos();
                }
                break;
            }
        }
    });
    QObject::connect(cDef, &QPushButton::clicked, &dlg, [&]() {
        QListWidgetItem *cur = comboList->currentItem();
        if(!cur) {
            return;
        }
        const QString id = cur->data(Qt::UserRole).toString();
        const QList<WoSavedAccountCombo> list = savedCombos();
        bool alreadyDef = false;
        for(int i = 0; i < list.size(); ++i) {
            if(list.at(i).id == id && list.at(i).isDefault) {
                alreadyDef = true;
                break;
            }
        }
        setDefaultComboId(alreadyDef ? QString() : id);
        reloadCombos();
    });
    QObject::connect(cDel, &QPushButton::clicked, &dlg, [&]() {
        QListWidgetItem *cur = comboList->currentItem();
        if(!cur) {
            return;
        }
        const QString id = cur->data(Qt::UserRole).toString();
        QList<WoSavedAccountCombo> list = savedCombos();
        for(int i = 0; i < list.size(); ++i) {
            if(list.at(i).id == id) {
                list.removeAt(i);
                saveCombos(list);
                reloadCombos();
                break;
            }
        }
    });
    tabs->addTab(tabCombos, trVault("Account Combos (User + Pass)"));

    // Tab 2: Saved Passwords
    QWidget *tabPass = new QWidget(tabs);
    QVBoxLayout *pLay = new QVBoxLayout(tabPass);
    QListWidget *passList = new QListWidget(tabPass);
    pLay->addWidget(passList, 1);

    auto reloadPasses = [passList]() {
        passList->clear();
        const QList<WoSavedPassword> items = savedPasswords();
        for(int i = 0; i < items.size(); ++i) {
            const WoSavedPassword &p = items.at(i);
            QString txt = WoCredentialVaultUtil::formatPasswordDisplay(p);
            if(p.isDefault) {
                txt.prepend(starPrefix());
            }
            QListWidgetItem *li = new QListWidgetItem(txt, passList);
            li->setData(Qt::UserRole, p.id);
        }
    };

    QHBoxLayout *pBtnRow = new QHBoxLayout();
    QPushButton *pAdd = new QPushButton(trVault("Add..."), tabPass);
    QPushButton *pEdit = new QPushButton(trVault("Edit..."), tabPass);
    QPushButton *pDef = new QPushButton(trVault("Toggle Default"), tabPass);
    QPushButton *pDel = new QPushButton(trVault("Delete"), tabPass);
    pBtnRow->addWidget(pAdd);
    pBtnRow->addWidget(pEdit);
    pBtnRow->addWidget(pDef);
    pBtnRow->addWidget(pDel);
    pBtnRow->addStretch(1);
    pLay->addLayout(pBtnRow);

    QObject::connect(pAdd, &QPushButton::clicked, &dlg, [&]() {
        WoSavedPassword item;
        if(showPasswordEditDialog(&dlg, &item, true)) {
            addSavedPassword(item.label, item.password, item.isDefault);
            reloadPasses();
        }
    });
    QObject::connect(pEdit, &QPushButton::clicked, &dlg, [&]() {
        QListWidgetItem *cur = passList->currentItem();
        if(!cur) {
            return;
        }
        const QString id = cur->data(Qt::UserRole).toString();
        QList<WoSavedPassword> list = savedPasswords();
        for(int i = 0; i < list.size(); ++i) {
            if(list.at(i).id == id) {
                WoSavedPassword item = list.at(i);
                if(showPasswordEditDialog(&dlg, &item, false)) {
                    if(item.isDefault) {
                        for(int j = 0; j < list.size(); ++j) {
                            list[j].isDefault = false;
                        }
                    }
                    list[i] = item;
                    savePasswords(list);
                    reloadPasses();
                }
                break;
            }
        }
    });
    QObject::connect(pDef, &QPushButton::clicked, &dlg, [&]() {
        QListWidgetItem *cur = passList->currentItem();
        if(!cur) {
            return;
        }
        const QString id = cur->data(Qt::UserRole).toString();
        const QList<WoSavedPassword> list = savedPasswords();
        bool alreadyDef = false;
        for(int i = 0; i < list.size(); ++i) {
            if(list.at(i).id == id && list.at(i).isDefault) {
                alreadyDef = true;
                break;
            }
        }
        setDefaultPasswordId(alreadyDef ? QString() : id);
        reloadPasses();
    });
    QObject::connect(pDel, &QPushButton::clicked, &dlg, [&]() {
        QListWidgetItem *cur = passList->currentItem();
        if(!cur) {
            return;
        }
        const QString id = cur->data(Qt::UserRole).toString();
        QList<WoSavedPassword> list = savedPasswords();
        for(int i = 0; i < list.size(); ++i) {
            if(list.at(i).id == id) {
                list.removeAt(i);
                savePasswords(list);
                reloadPasses();
                break;
            }
        }
    });
    tabs->addTab(tabPass, trVault("Saved Passwords"));

    root->addWidget(tabs, 1);

    QHBoxLayout *closeRow = new QHBoxLayout();
    closeRow->addStretch(1);
    QPushButton *btnClose = new QPushButton(trVault("Close"), &dlg);
    closeRow->addWidget(btnClose);
    root->addLayout(closeRow);
    QObject::connect(btnClose, &QPushButton::clicked, &dlg, &QDialog::accept);

    const QList<QPushButton*> allBtns = dlg.findChildren<QPushButton*>();
    for(QPushButton *b : allBtns) {
        b->setAutoDefault(false);
        b->setDefault(false);
    }
    btnClose->setAutoDefault(true);
    btnClose->setDefault(true);

    reloadCombos();
    reloadPasses();
    dlg.exec();
}
