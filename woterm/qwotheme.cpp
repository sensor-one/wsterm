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

#include "qwotheme.h"

#include <private/qabstractfileengine_p.h>
#include <private/qfsfileengine_p.h>
#include "private/qfilesystemengine_p.h"

#include "qwosetting.h"
#include "qwoapplication.h"

#include <QStyleFactory>
#include <QStyle>
#include <QPalette>
#include <QDebug>
#include <QApplication>
#include <QDir>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQuickStyle>


Q_GLOBAL_STATIC(QWoTheme, gWoTheme)


class FileEngineHandler : public QAbstractFileEngineHandler
{
private:
    QPointer<QWoTheme> m_theme;
public:
    FileEngineHandler(QWoTheme *theme)
        : QAbstractFileEngineHandler()
        , m_theme(theme){
    }

    virtual ~FileEngineHandler() {

    }

    virtual QAbstractFileEngine *create(const QString &file) const {
        return m_theme->create(file);
    }
};

QWoTheme::QWoTheme(QObject *parent)
    : QObject(parent)
{
    m_handler = new FileEngineHandler(this);
    QStringList styles = QStyleFactory::keys();
    qDebug() << "embeded style list: " << styles;
    QApplication::setStyle("fusion");
    QQuickStyle::setStyle("fusion");    
    reload();
    m_skinUniqueName = QWoSetting::value("skin/current", "dige-black").toString();
    if(!loadSkinByUniqueName(m_skinUniqueName) && !m_skins.isEmpty()) {
        loadSkinByUniqueName(m_skins.firstKey());
    }
}

QWoTheme::~QWoTheme()
{
    delete m_handler;
}

QWoTheme *QWoTheme::instance()
{
    return gWoTheme;
}

QString QWoTheme::skinUniqueName() const
{
    // do not read directly from configure, because maybe it would not exit or block any more when changed the skin.
    // return QWoSetting::value("skin/current", "black").toString();
    //
    return m_skinUniqueName;
}

bool QWoTheme::isDarkSkin() const
{
    return m_skinUniqueName != QLatin1String("light");
}

QColor QWoTheme::windowBackgroundColor() const
{
    if(m_skinUniqueName == QLatin1String("light")) {
        return QColor(243, 243, 243);
    }
    if(m_skinUniqueName == QLatin1String("blue")) {
        return QColor(0, 26, 64);
    }
    if(m_skinUniqueName == QLatin1String("gold")) {
        return QColor(87, 67, 13);
    }
    if(m_skinUniqueName == QLatin1String("dige-black")) {
        return QColor(0x14, 0x14, 0x14);
    }
    if(m_skinUniqueName == QLatin1String("dige-obsidian")) {
        return QColor(0x0f, 0x12, 0x18);
    }
    if(m_skinUniqueName == QLatin1String("dige-matte")) {
        return QColor(0x1c, 0x1c, 0x1c);
    }
    return QColor(0x1e, 0x1e, 0x1e);
}

void QWoTheme::applyPaletteForSkin(const QString &name)
{
    QPalette pal = QApplication::style() ? QApplication::style()->standardPalette() : QPalette();
    if(name == QLatin1String("light")) {
        pal.setColor(QPalette::Window, QColor(243, 243, 243));
        pal.setColor(QPalette::WindowText, QColor(51, 51, 51));
        pal.setColor(QPalette::Base, Qt::white);
        pal.setColor(QPalette::AlternateBase, QColor(245, 245, 245));
        pal.setColor(QPalette::Text, QColor(34, 34, 34));
        pal.setColor(QPalette::Button, QColor(236, 236, 236));
        pal.setColor(QPalette::ButtonText, QColor(34, 34, 34));
    }else if(name == QLatin1String("blue")) {
        pal.setColor(QPalette::Window, QColor(0, 26, 64));
        pal.setColor(QPalette::WindowText, QColor(220, 232, 248));
        pal.setColor(QPalette::Base, QColor(0, 20, 50));
        pal.setColor(QPalette::AlternateBase, QColor(0, 26, 64));
        pal.setColor(QPalette::Text, QColor(225, 235, 250));
        pal.setColor(QPalette::Button, QColor(10, 45, 100));
        pal.setColor(QPalette::ButtonText, QColor(225, 235, 250));
        pal.setColor(QPalette::Highlight, QColor(14, 99, 156));
        pal.setColor(QPalette::HighlightedText, Qt::white);
    }else if(name == QLatin1String("gold")) {
        pal.setColor(QPalette::Window, QColor(87, 67, 13));
        pal.setColor(QPalette::WindowText, QColor(255, 251, 230));
        pal.setColor(QPalette::Base, QColor(62, 47, 9));
        pal.setColor(QPalette::AlternateBase, QColor(87, 67, 13));
        pal.setColor(QPalette::Text, QColor(255, 251, 230));
        pal.setColor(QPalette::Button, QColor(118, 90, 20));
        pal.setColor(QPalette::ButtonText, QColor(255, 251, 230));
        pal.setColor(QPalette::Highlight, QColor(205, 155, 29));
        pal.setColor(QPalette::HighlightedText, QColor(35, 35, 35));
    }else if(name == QLatin1String("dige-black")) {
        pal.setColor(QPalette::Window, QColor(0x14, 0x14, 0x14));
        pal.setColor(QPalette::WindowText, QColor(0xd6, 0xd6, 0xd6));
        pal.setColor(QPalette::Base, QColor(0x12, 0x12, 0x12));
        pal.setColor(QPalette::AlternateBase, QColor(0x17, 0x17, 0x17));
        pal.setColor(QPalette::ToolTipBase, QColor(0x1d, 0x1d, 0x1d));
        pal.setColor(QPalette::ToolTipText, QColor(0xd6, 0xd6, 0xd6));
        pal.setColor(QPalette::Text, QColor(0xd6, 0xd6, 0xd6));
        pal.setColor(QPalette::Button, QColor(0x1d, 0x1d, 0x1d));
        pal.setColor(QPalette::ButtonText, QColor(0xd6, 0xd6, 0xd6));
        pal.setColor(QPalette::BrightText, Qt::white);
        pal.setColor(QPalette::Highlight, QColor(0x1e, 0x3a, 0x5f));
        pal.setColor(QPalette::HighlightedText, Qt::white);
        pal.setColor(QPalette::Disabled, QPalette::Text, QColor(0x66, 0x6a, 0x70));
        pal.setColor(QPalette::Disabled, QPalette::ButtonText, QColor(0x66, 0x6a, 0x70));
    }else if(name == QLatin1String("dige-obsidian")) {
        pal.setColor(QPalette::Window, QColor(0x0f, 0x12, 0x18));
        pal.setColor(QPalette::WindowText, QColor(0xd4, 0xdc, 0xe8));
        pal.setColor(QPalette::Base, QColor(0x0e, 0x11, 0x17));
        pal.setColor(QPalette::AlternateBase, QColor(0x13, 0x17, 0x20));
        pal.setColor(QPalette::ToolTipBase, QColor(0x18, 0x1d, 0x27));
        pal.setColor(QPalette::ToolTipText, QColor(0xd4, 0xdc, 0xe8));
        pal.setColor(QPalette::Text, QColor(0xd4, 0xdc, 0xe8));
        pal.setColor(QPalette::Button, QColor(0x18, 0x1d, 0x27));
        pal.setColor(QPalette::ButtonText, QColor(0xd4, 0xdc, 0xe8));
        pal.setColor(QPalette::BrightText, Qt::white);
        pal.setColor(QPalette::Highlight, QColor(0x1d, 0x3b, 0x66));
        pal.setColor(QPalette::HighlightedText, Qt::white);
        pal.setColor(QPalette::Disabled, QPalette::Text, QColor(0x61, 0x6d, 0x82));
        pal.setColor(QPalette::Disabled, QPalette::ButtonText, QColor(0x61, 0x6d, 0x82));
    }else if(name == QLatin1String("dige-matte")) {
        pal.setColor(QPalette::Window, QColor(0x1c, 0x1c, 0x1c));
        pal.setColor(QPalette::WindowText, QColor(0xdc, 0xdc, 0xd6));
        pal.setColor(QPalette::Base, QColor(0x11, 0x11, 0x11));
        pal.setColor(QPalette::AlternateBase, QColor(0x15, 0x15, 0x15));
        pal.setColor(QPalette::ToolTipBase, QColor(0x18, 0x18, 0x18));
        pal.setColor(QPalette::ToolTipText, QColor(0xdc, 0xdc, 0xd6));
        pal.setColor(QPalette::Text, QColor(0xdc, 0xdc, 0xd6));
        pal.setColor(QPalette::Button, QColor(0x18, 0x18, 0x18));
        pal.setColor(QPalette::ButtonText, QColor(0xdc, 0xdc, 0xd6));
        pal.setColor(QPalette::BrightText, Qt::white);
        pal.setColor(QPalette::Highlight, QColor(0x23, 0x42, 0x68));
        pal.setColor(QPalette::HighlightedText, Qt::white);
        pal.setColor(QPalette::Disabled, QPalette::Text, QColor(0x6b, 0x6b, 0x66));
        pal.setColor(QPalette::Disabled, QPalette::ButtonText, QColor(0x6b, 0x6b, 0x66));
    }else{
        pal.setColor(QPalette::Window, QColor(0x1e, 0x1e, 0x1e));
        pal.setColor(QPalette::WindowText, QColor(0xd4, 0xd4, 0xd4));
        pal.setColor(QPalette::Base, QColor(0x1e, 0x1e, 0x1e));
        pal.setColor(QPalette::AlternateBase, QColor(0x25, 0x25, 0x26));
        pal.setColor(QPalette::ToolTipBase, QColor(0x25, 0x25, 0x26));
        pal.setColor(QPalette::ToolTipText, QColor(0xd4, 0xd4, 0xd4));
        pal.setColor(QPalette::Text, QColor(0xd4, 0xd4, 0xd4));
        pal.setColor(QPalette::Button, QColor(0x2d, 0x2d, 0x2d));
        pal.setColor(QPalette::ButtonText, QColor(0xd4, 0xd4, 0xd4));
        pal.setColor(QPalette::BrightText, Qt::white);
        pal.setColor(QPalette::Highlight, QColor(0x09, 0x47, 0x71));
        pal.setColor(QPalette::HighlightedText, Qt::white);
        pal.setColor(QPalette::Disabled, QPalette::Text, QColor(0x6e, 0x6e, 0x6e));
        pal.setColor(QPalette::Disabled, QPalette::ButtonText, QColor(0x6e, 0x6e, 0x6e));
    }
    QApplication::setPalette(pal);
}

void QWoTheme::setSkinUniqueName(const QString &name)
{
    QWoSetting::setValue("skin/current", name);
}

QString QWoTheme::skinPathByUniqueName(const QString &name)
{
    if(!m_skins.contains(name)) {
        return QString();
    }
    SkinData sd = m_skins.value(name);
    return sd.path;
}

QMap<QString, QString> QWoTheme::skinFriendNames()
{
    QMap<QString, QString> names;
    QString type = QWoSetting::languageTypeAsBCP47Field();
    for(auto it = m_skins.begin(); it != m_skins.end(); it++) {
        const SkinData& sd = *it;
        QString display = sd.names.value(type);
        if(display.isEmpty()) {
            display = sd.names.value(QStringLiteral("en"), it.key());
        }
        names.insert(it.key(), display);
    }
    return names;
}

void QWoTheme::addCustomSkinPaths(const QStringList &paths)
{
    m_customSkinPaths = paths;
}

QIcon QWoTheme::icon(const QString &fileName)
{
    return QIcon();
}

QAbstractFileEngine *QWoTheme::create(const QString &file) const
{
    static QString skinRelativePrefix = "../private/skins";
    static QString skinsPath;
    if(skinsPath.isEmpty()) {
        skinsPath = QDir::cleanPath(QWoSetting::privatePath() + "/skins");
        skinsPath = skinsPath.toLower();
        //qInfo() << "QWoTheme::create" << skinsPath;
    }
    if(!file.startsWith(skinRelativePrefix)) {
        QString fileLower = file.toLower();
        if(!fileLower.contains(skinsPath)) {
            //qInfo() << "QWoTheme::create" << fileLower << skinsPath;
            return nullptr;
        }
    }
    if(file.endsWith("skin.json")) {
        return nullptr;
    }
    bool isImage = file.endsWith(".png") || file.endsWith(".jpg");
    if(!isImage) {
        return nullptr;
    }
    int pos = file.lastIndexOf(QStringLiteral("skins/"));
    if(pos < 0) {
        return nullptr;
    }
    QString skinName = file.mid(pos + 6);
    pos = skinName.indexOf('/');
    if(pos <= 0) {
        return nullptr;
    }
    QString uname = skinName.left(pos);
    if(!m_skins.contains(uname)) {
        return nullptr;
    }
    QString relFile = skinName.mid(pos+1);
    QString fileSkin = skinPath() + "/" + relFile;
    if(!(QFSFileEngine(fileSkin).fileFlags(QAbstractFileEngine::ExistsFlag) & QAbstractFileEngine::ExistsFlag)) {
        const QString fallbackBase = m_skins.value(QStringLiteral("black")).path;
        if(!fallbackBase.isEmpty()) {
            const QString fallbackFile = fallbackBase + "/" + relFile;
            if(QFSFileEngine(fallbackFile).fileFlags(QAbstractFileEngine::ExistsFlag) & QAbstractFileEngine::ExistsFlag) {
                fileSkin = fallbackFile;
            }
        }
    }
    return new QFSFileEngine(fileSkin);
}

void QWoTheme::reload()
{
    QString pathApp = QCoreApplication::applicationDirPath();
    QStringList paths = m_customSkinPaths;
    QString path = QDir::cleanPath(pathApp + "/../private/skins");
    paths.append(path);
    m_skins.clear();
    for(auto it = paths.begin(); it != paths.end(); it++) {
        QString path = *it;
        QDir dir;
        if(dir.cd(path)) {
            QList<QFileInfo> fis = dir.entryInfoList(QDir::Dirs|QDir::NoDotAndDotDot);
            for(int i = 0; i < fis.length(); i++) {
                QFileInfo& fi = fis[i];
                qDebug() << fi.fileName() << fi.absoluteFilePath();
                QString jsonFile = fi.absoluteFilePath() + "/skin.json";
                if(!QFile::exists(jsonFile)) {
                    continue;
                }
                QFile f(jsonFile);
                if(!f.open(QFile::ReadOnly)) {
                    continue;
                }
                QByteArray all = f.readAll();
                QJsonDocument jsdoc = QJsonDocument::fromJson(all);
                if(jsdoc.isEmpty()) {
                    continue;
                }
                QJsonObject root = jsdoc.object();
                QString desktop = root.value("desktop").toString();
                QJsonObject names = root.value("names").toObject();
                if(names.isEmpty() || desktop.isEmpty()) {
                    continue;
                }
                QString qssDesk = QDir::cleanPath(fi.absoluteFilePath() + "/" + desktop);
                if(!QFile::exists(qssDesk)) {
                    continue;
                }

                SkinData sd;
                sd.path = fi.absoluteFilePath();
                sd.qssFile = qssDesk;
                for(auto it = names.begin(); it != names.end(); it++) {
                    sd.names.insert(it.key(), it.value().toString());
                }
                m_skins.insert(fi.fileName(), sd);
            }
        }
    }
}

bool QWoTheme::loadSkinByUniqueName(const QString &name)
{
    if(!m_skins.contains(name)) {
        return false;
    }
    qDebug() << "loadSkinByUniqueName" << name;
    const SkinData& sd = m_skins.value(name);
    QFile f(sd.qssFile);
    if(!f.open(QFile::ReadOnly)) {
        return false;
    }
    QByteArray qss = f.readAll();
    f.close();
    m_skinUniqueName = name;
    applyPaletteForSkin(name);
    QWoApplication::instance()->setStyleSheet(qss);
    return true;
}

QString QWoTheme::skinPath() const
{
    QString name = skinUniqueName();
    const SkinData& sd = m_skins.value(name);
    if(!sd.isValid()) {
        return QString();
    }
    return sd.path;
}
