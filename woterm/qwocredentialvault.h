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

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

class QComboBox;
class QLineEdit;
class QToolButton;
class QWidget;

struct WoSavedPassword {
    QString id;
    QString label;
    QString password;
    bool isDefault = false;
};

struct WoSavedAccountCombo {
    QString id;
    QString label;
    QString username;
    QString password;
    bool isDefault = false;
};

namespace WoCredentialVaultUtil {

inline QString maskPasswordHint(const QString &password)
{
    const QString dots = QString::fromUtf8("\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2");
    if(password.size() <= 3) {
        return dots;
    }
    return password.left(2) + dots;
}

inline QString formatPasswordDisplay(const WoSavedPassword &item)
{
    const QString lbl = item.label.trimmed();
    if(!lbl.isEmpty()) {
        return lbl;
    }
    return maskPasswordHint(item.password);
}

inline QString formatComboDisplay(const WoSavedAccountCombo &item)
{
    const QString lbl = item.label.trimmed();
    const QString usr = item.username.trimmed();
    if(!lbl.isEmpty() && !usr.isEmpty()) {
        return QStringLiteral("%1 (%2)").arg(lbl, usr);
    }
    if(!lbl.isEmpty()) {
        return lbl;
    }
    if(!usr.isEmpty()) {
        return QStringLiteral("%1 / %2").arg(usr, maskPasswordHint(item.password));
    }
    return maskPasswordHint(item.password);
}

inline QStringList normalizeUsernames(const QStringList &raw, int maxCount = 30)
{
    QStringList out;
    for(int i = 0; i < raw.size(); ++i) {
        const QString u = raw.at(i).trimmed();
        if(!u.isEmpty() && !out.contains(u)) {
            out.append(u);
            if(out.size() >= maxCount) {
                break;
            }
        }
    }
    if(!out.contains(QStringLiteral("root"))) {
        if(out.isEmpty()) {
            out.append(QStringLiteral("root"));
        }else if(out.size() < maxCount) {
            out.append(QStringLiteral("root"));
        }
    }
    return out;
}

inline QString serializePasswords(const QList<WoSavedPassword> &list)
{
    QJsonArray arr;
    for(int i = 0; i < list.size(); ++i) {
        const WoSavedPassword &p = list.at(i);
        if(p.password.isEmpty()) {
            continue;
        }
        QJsonObject obj;
        obj.insert(QStringLiteral("id"), p.id);
        obj.insert(QStringLiteral("label"), p.label);
        obj.insert(QStringLiteral("password"), p.password);
        if(p.isDefault) {
            obj.insert(QStringLiteral("default"), true);
        }
        arr.append(obj);
    }
    return QString::fromUtf8(QJsonDocument(arr).toJson(QJsonDocument::Compact));
}

inline QList<WoSavedPassword> deserializePasswords(const QString &json)
{
    QList<WoSavedPassword> out;
    if(json.trimmed().isEmpty()) {
        return out;
    }
    QJsonParseError err;
    QJsonDocument doc = QJsonDocument::fromJson(json.toUtf8(), &err);
    if(err.error != QJsonParseError::NoError || !doc.isArray()) {
        return out;
    }
    const QJsonArray arr = doc.array();
    bool sawDefault = false;
    for(int i = 0; i < arr.size(); ++i) {
        const QJsonObject obj = arr.at(i).toObject();
        const QString pwd = obj.value(QStringLiteral("password")).toString();
        if(pwd.isEmpty()) {
            continue;
        }
        WoSavedPassword item;
        item.id = obj.value(QStringLiteral("id")).toString();
        item.label = obj.value(QStringLiteral("label")).toString();
        item.password = pwd;
        item.isDefault = obj.value(QStringLiteral("default")).toBool(false) && !sawDefault;
        if(item.isDefault) {
            sawDefault = true;
        }
        out.append(item);
    }
    return out;
}

inline QString serializeCombos(const QList<WoSavedAccountCombo> &list)
{
    QJsonArray arr;
    for(int i = 0; i < list.size(); ++i) {
        const WoSavedAccountCombo &c = list.at(i);
        if(c.username.trimmed().isEmpty() && c.password.isEmpty()) {
            continue;
        }
        QJsonObject obj;
        obj.insert(QStringLiteral("id"), c.id);
        obj.insert(QStringLiteral("label"), c.label);
        obj.insert(QStringLiteral("username"), c.username);
        obj.insert(QStringLiteral("password"), c.password);
        if(c.isDefault) {
            obj.insert(QStringLiteral("default"), true);
        }
        arr.append(obj);
    }
    return QString::fromUtf8(QJsonDocument(arr).toJson(QJsonDocument::Compact));
}

inline QList<WoSavedAccountCombo> deserializeCombos(const QString &json)
{
    QList<WoSavedAccountCombo> out;
    if(json.trimmed().isEmpty()) {
        return out;
    }
    QJsonParseError err;
    QJsonDocument doc = QJsonDocument::fromJson(json.toUtf8(), &err);
    if(err.error != QJsonParseError::NoError || !doc.isArray()) {
        return out;
    }
    const QJsonArray arr = doc.array();
    bool sawDefault = false;
    for(int i = 0; i < arr.size(); ++i) {
        const QJsonObject obj = arr.at(i).toObject();
        const QString user = obj.value(QStringLiteral("username")).toString();
        const QString pwd = obj.value(QStringLiteral("password")).toString();
        if(user.trimmed().isEmpty() && pwd.isEmpty()) {
            continue;
        }
        WoSavedAccountCombo item;
        item.id = obj.value(QStringLiteral("id")).toString();
        item.label = obj.value(QStringLiteral("label")).toString();
        item.username = user;
        item.password = pwd;
        item.isDefault = obj.value(QStringLiteral("default")).toBool(false) && !sawDefault;
        if(item.isDefault) {
            sawDefault = true;
        }
        out.append(item);
    }
    return out;
}

inline void resolveNewSessionDefaults(const QString &defaultUser,
                                      const QList<WoSavedPassword> &passwords,
                                      const QList<WoSavedAccountCombo> &combos,
                                      QString *outUser,
                                      QString *outPass)
{
    if(outUser) {
        outUser->clear();
    }
    if(outPass) {
        outPass->clear();
    }
    for(int i = 0; i < combos.size(); ++i) {
        if(combos.at(i).isDefault) {
            if(outUser) {
                *outUser = combos.at(i).username;
            }
            if(outPass) {
                *outPass = combos.at(i).password;
            }
            return;
        }
    }
    if(outUser && !defaultUser.trimmed().isEmpty()) {
        *outUser = defaultUser.trimmed();
    }
    if(outPass) {
        for(int i = 0; i < passwords.size(); ++i) {
            if(passwords.at(i).isDefault) {
                *outPass = passwords.at(i).password;
                break;
            }
        }
    }
}

} // namespace WoCredentialVaultUtil

class QWoCredentialVault
{
public:
    static void migrateLegacyCredentials();
    static QStringList savedUsernames();
    static QString defaultUsername();
    static void setDefaultUsername(const QString &username);
    static void recordUsername(const QString &username);
    static void removeUsername(const QString &username);

    static QList<WoSavedPassword> savedPasswords();
    static void savePasswords(const QList<WoSavedPassword> &list);
    static void addSavedPassword(const QString &label, const QString &password, bool asDefault = false);
    static void setDefaultPasswordId(const QString &id);

    static QList<WoSavedAccountCombo> savedCombos();
    static void saveCombos(const QList<WoSavedAccountCombo> &list);
    static void addSavedCombo(const QString &label, const QString &username, const QString &password, bool asDefault = false);
    static void setDefaultComboId(const QString &id);

    static void applyNewSessionDefaults(QLineEdit *userEdit, QLineEdit *passEdit);

    static QToolButton *createUsernamePickerButton(QLineEdit *userEdit, QWidget *parent);
    static QToolButton *createComboPickerButton(QLineEdit *userEdit, QLineEdit *passEdit, QWidget *parent, QComboBox *authCombo = nullptr);
    static QToolButton *createPasswordPickerButton(QLineEdit *passEdit, QWidget *parent, bool includeComboPasswords = false);
    static void openManagerDialog(QWidget *parent);
};
