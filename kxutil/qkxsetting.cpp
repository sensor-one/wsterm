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

#include "qkxsetting.h"

#include <QSettings>
#include <QDir>
#include <QStandardPaths>
#include <QTranslator>
#include <QTcpServer>
#include <QUuid>
#include <QDateTime>
#include <QDebug>
#include <QCryptographicHash>
#include <QCoreApplication>

#define APPLICATION_DATA_PATH ("APP_DATA_PATH")

static QSettings::Format myFormat = QSettings::IniFormat;
Q_GLOBAL_STATIC_WITH_ARGS(QSettings, gSettings, (QKxSetting::applicationConfigPath(), myFormat))

QKxSetting::QKxSetting(QObject *parent)
    : QObject(parent)
{

}

void QKxSetting::setValue(const QString &key, const QVariant &v)
{
    gSettings->setValue(key, v);
    gSettings->sync();
}

QVariant QKxSetting::value(const QString &key, const QVariant &defval)
{
    //qDebug() << "fileName" << gSettings->fileName();
    return gSettings->value(key, defval);
}

void QKxSetting::remove(const QString &key)
{
    gSettings->remove(key);
}

void QKxSetting::sync()
{
    gSettings->sync();
}

void QKxSetting::resetFormat(int fmt)
{
    myFormat = (QSettings::Format)fmt;
}

QString QKxSetting::applicationName()
{
    static QString name;
    if(name.isEmpty()) {
        QString tmp = applicationFilePath();
        QStringList dps = tmp.split('/');
        name = dps.last();
        if(name.endsWith(".exe")) {
            int idx = name.lastIndexOf(".exe");
            name = name.left(idx);
        }
    }
    return name;
}

QString QKxSetting::applicationDirPath()
{
    static QString path;
    if(path.isEmpty()) {
        QString tmp = applicationFilePath();
        QStringList dps = tmp.split('/');
        dps.pop_back();
        path = dps.join('/');
    }
    return path;
}

#if defined (Q_OS_WIN)
#include <windows.h>
QString QKxSetting::applicationFilePath()
{
    static QString path;
    if(path.isEmpty()) {
        char buffer[1024] = {0};
        ::GetModuleFileNameA(0, buffer, 1023);
        path = buffer;// application
    }
    path = QDir::cleanPath(path);
    return path;
}
#elif defined (Q_OS_MAC)
#include <CoreFoundation/CoreFoundation.h>
#include <mach-o/dyld.h>
#if __MAC_OS_X_VERSION_MAX_ALLOWED >= 1050
# include <objc/runtime.h>
# include <objc/message.h>
#else
# include <objc/objc-runtime.h>
#endif
QString QKxSetting::applicationFilePath()
{
    static QString path;
    if(!path.isEmpty()) {
        return path;
    }

    CFURLRef bundleURL(CFBundleCopyExecutableURL(CFBundleGetMainBundle()));
    if(bundleURL) {
        CFStringRef cfPath(CFURLCopyFileSystemPath(bundleURL, kCFURLPOSIXPathStyle));
        if(cfPath){
            path = QString::fromCFString(cfPath);
        }
    }

    if(path.isEmpty()) {
        char tmp[1024] = {0};
        int cnt = 1024;
        if(_NSGetExecutablePath(tmp, (uint32_t*)&cnt) == 0) {
            path = QString::fromLatin1(tmp);
        }
    }
    if(path.isEmpty()) {
        path = QCoreApplication::applicationFilePath();
    }
    path = QDir::cleanPath(path);
    return path;
}
#else
QString QKxSetting::applicationFilePath()
{
    static QString path;
    if(path.isEmpty()) {
        char szFile[128] = {0};
        sprintf(szFile, "/proc/self/cmdline");
        FILE *f = fopen(szFile, "r");
        if(f == nullptr) {
            return "";
        }
        QByteArray cmd;
        cmd.resize(1024);
        int n = fread(cmd.data(), 1, 1023, f);
        cmd.resize(n);
        QByteArrayList args = cmd.split(' ');
        QFileInfo fi(args[0]);
        QString tmp = fi.absoluteFilePath();
        path = QDir::cleanPath(tmp);
    }
    return path;
}
#endif

void QKxSetting::updateStartTime()
{
    QDateTime t = QDateTime::currentDateTime();
    QString tm = t.toString(Qt::ISODate);
    QKxSetting::setValue("startTime", tm);
}

QByteArray QKxSetting::uuid()
{
    QString path = QKxSetting::applicationDataPath();
    path.append("/uid");
    QDir d(path);
    path = d.absoluteFilePath(path);
    QFile f(path);
    if(f.exists()) {
        if(f.open(QFile::ReadOnly)) {
            QByteArray line = f.readLine(100);
            QUuid uid = QUuid::fromRfc4122(QByteArray::fromBase64(line));
            if(!uid.isNull()) {
                return line;
            }
        }
        f.remove();
    }
    if(f.open(QFile::WriteOnly)) {
        QUuid uid = QUuid::createUuid();
        QByteArray id = uid.toRfc4122().toBase64(QByteArray::OmitTrailingEquals);
        f.write(id);
        return id;
    }
    return "";
}

QString QKxSetting::ensurePath(const QString &id)
{
    QString path = QKxSetting::applicationDataPath() + "/" + id;
    QFileInfo fi(path);
    if(fi.exists()) {
        if(!fi.isDir()) {
            if(!fi.isFile()) {
                return QString("");
            }
            if(!QFile::remove(path)) {
                return QString("");
            }
            QDir d;
            d.mkpath(path);
            return path;
        }
    }else{
        QDir d;
        d.mkpath(path);
    }
    return path;
}

QString QKxSetting::applicationConfigPath()
{
    QString appName = applicationName();
    static QString path = QDir::cleanPath(QString("%1/%2.cfg").arg(QKxSetting::applicationDataPath()).arg(appName));
    if(!QFile::exists(path)) {
        QFile f(path);
        f.open(QIODevice::WriteOnly);
    }
#ifdef Q_OS_UNIX
    // Older releases made configuration files readable and writable by other users.
    const auto permissions = QFile::permissions(path);
    if(permissions & (QFileDevice::ReadGroup | QFileDevice::WriteGroup | QFileDevice::ReadOther | QFileDevice::WriteOther)) {
        QFile::setPermissions(path, permissions & (QFileDevice::ReadOwner | QFileDevice::WriteOwner));
    }
#endif
    return path;
}

QString QKxSetting::logFilePath()
{
    return specialFilePath("log");
}

static bool copyLegacyDirectoryContents(const QString &srcRoot, const QString &dstRoot, int depth, int &copiedFiles)
{
    QDir srcDir(srcRoot);
    if(!srcDir.exists()) {
        return false;
    }
    if(!QDir().mkpath(dstRoot)) {
        return false;
    }
    const QFileInfoList entries = srcDir.entryInfoList(
        QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot,
        QDir::DirsFirst | QDir::Name);
    for(const QFileInfo &fi : entries) {
        if(fi.isSymLink()) {
            continue;
        }
        const QString name = fi.fileName();
        if(depth == 0) {
            const QString lower = name.toLower();
            if(lower == QLatin1String("trace.log")
               || lower == QLatin1String("tunnel.log")
               || lower == QLatin1String("sftpcache")
               || lower == QLatin1String("sftpview")
               || lower == QLatin1String("webview2")
               || lower == QLatin1String(".migrated_from_legacy")) {
                continue;
            }
        }
        const QString srcPath = fi.absoluteFilePath();
        const QString dstPath = QDir::cleanPath(dstRoot + QLatin1Char('/') + name);
        if(fi.isDir()) {
            copyLegacyDirectoryContents(srcPath, dstPath, depth + 1, copiedFiles);
        }else if(fi.isFile()) {
            if(!QFile::exists(dstPath)) {
                if(QFile::copy(srcPath, dstPath)) {
#ifdef Q_OS_UNIX
                    if(name.endsWith(QLatin1String(".cfg"), Qt::CaseInsensitive)
                       || name.endsWith(QLatin1String(".db"), Qt::CaseInsensitive)) {
                        QFile::setPermissions(dstPath, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
                    }
#endif
                    ++copiedFiles;
                }
            }
        }
    }
    return true;
}

bool QKxSetting::migrateLegacyDataDir(const QString &legacyDir, const QString &targetDir)
{
    const QString srcClean = QDir::cleanPath(legacyDir);
    const QString dstClean = QDir::cleanPath(targetDir);
    if(srcClean.isEmpty() || dstClean.isEmpty() || QDir(srcClean) == QDir(dstClean)) {
        return false;
    }
    QDir src(srcClean);
    if(!src.exists()) {
        return false;
    }
    // Only migrate when the legacy FOSTerm directory actually contains user data.
    if(!src.exists(QStringLiteral("server.db"))
       && !src.exists(QStringLiteral("fosterm.cfg"))
       && !src.exists(QStringLiteral("fostermd.cfg"))) {
        return false;
    }
    QDir dst(dstClean);
    // Never overwrite an already-initialized or previously migrated target directory.
    if(dst.exists(QStringLiteral("server.db"))
       || dst.exists(QStringLiteral("fosterm.cfg"))
       || dst.exists(QStringLiteral("fostermd.cfg"))
       || dst.exists(QStringLiteral(".migrated_from_legacy"))) {
        return false;
    }
    int copiedFiles = 0;
    if(!copyLegacyDirectoryContents(srcClean, dstClean, 0, copiedFiles)) {
        return false;
    }
    if(copiedFiles > 0) {
        QFile marker(QDir::cleanPath(dstClean + QStringLiteral("/.migrated_from_legacy")));
        if(marker.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
            marker.write(srcClean.toUtf8());
            marker.write("\n");
            marker.write(QDateTime::currentDateTimeUtc().toString(Qt::ISODate).toUtf8());
            marker.write("\n");
            marker.close();
        }
        return true;
    }
    return false;
}

QString QKxSetting::applicationDataPath()
{
    static QString userDataPath;

    if(userDataPath.isEmpty()){
        QByteArray wap = qgetenv(APPLICATION_DATA_PATH);
        if(wap.isEmpty()){
#if defined(Q_OS_WIN) || defined(Q_OS_MAC)
            QString base = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
#else
            QString base = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
#endif
            if(base.isEmpty()) {
                base = QStandardPaths::writableLocation(QStandardPaths::HomeLocation);
            }
            if(!base.isEmpty()) {
#ifdef QT_DEBUG
                const QString dirName = QStringLiteral("FOSTermd");
                const QString legacyRel = QStringLiteral("aoyiduo/wotermd/fostermd");
#else
                const QString dirName = QStringLiteral("FOSTerm");
                const QString legacyRel = QStringLiteral("aoyiduo/woterm/fosterm");
#endif
                userDataPath = QDir::cleanPath(base + QLatin1Char('/') + dirName);
                QStringList legacyCandidates;
                legacyCandidates << QDir::cleanPath(base + QLatin1Char('/') + legacyRel);
#ifdef Q_OS_MAC
                const QString cfgBase = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
                if(!cfgBase.isEmpty()) {
                    legacyCandidates << QDir::cleanPath(cfgBase + QLatin1Char('/') + legacyRel);
                }
#endif
                for(const QString &legacyPath : legacyCandidates) {
                    if(migrateLegacyDataDir(legacyPath, userDataPath)) {
                        qInfo() << "FOSTerm migrated legacy user data from" << legacyPath << "to" << userDataPath;
                        break;
                    }
                }
            }
        }else{
            userDataPath = QDir::cleanPath(QString::fromUtf8(wap));
        }
        QFileInfo fi(userDataPath);
        if(!fi.exists() || !fi.isDir()) {
            QDir dir;
            dir.rmpath(userDataPath);
            dir.mkpath(userDataPath);
        }
        qputenv(APPLICATION_DATA_PATH, userDataPath.toUtf8());

        qDebug() << "userDataPath:" << userDataPath;
    }
    return userDataPath;
}

QString QKxSetting::specialFilePath(const QString &name)
{
    QString path = QDir::cleanPath(applicationDataPath() + "/" + name);
    QFileInfo fi(path);
    if(!fi.exists() || !fi.isDir()) {
        QDir dir;
        dir.rmpath(path);
        dir.mkpath(path);
    }
    return path;
}
