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
#include <QLockFile>
#include <QTemporaryDir>
#include <QSaveFile>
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
        wchar_t buffer[32768] = {0};
        DWORD len = ::GetModuleFileNameW(0, buffer, 32767);
        if(len > 0) {
            path = QString::fromWCharArray(buffer, static_cast<int>(len));
        }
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
        int n = static_cast<int>(fread(cmd.data(), 1, 1023, f));
        fclose(f);
        cmd.resize(qMax(0, n));
        QByteArrayList args = cmd.split('\0');
        QFileInfo fi(QString::fromLocal8Bit(args.isEmpty() ? QByteArray() : args.at(0)));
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

namespace {
const QString migrationMarker = QStringLiteral(".migrated_from_legacy");
const QStringList profileFiles = {QStringLiteral("server.db"), QStringLiteral("fosterm.cfg"),
                                  QStringLiteral("fostermd.cfg")};

bool hasProfile(const QDir &dir)
{
    for(const QString &name : profileFiles) {
        if(dir.exists(name)) {
            return true;
        }
    }
    return false;
}

bool copyLegacyDirectoryContents(const QDir &src, const QDir &dst, bool topLevel)
{
    if(!src.isReadable() || !QDir().mkpath(dst.absolutePath())) {
        return false;
    }
    const auto entries = src.entryInfoList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot);
    for(const QFileInfo &fi : entries) {
        const QString name = fi.fileName();
        if(fi.isSymLink()) {
            continue;
        }
        if(topLevel) {
            const QString lower = name.toLower();
            if(lower == QLatin1String("trace.log")
               || lower == QLatin1String("tunnel.log")
               || lower == QLatin1String("sftpcache")
               || lower == QLatin1String("sftpview")
               || lower == QLatin1String("webview2")
               || lower == migrationMarker) {
                continue;
            }
        }
        const QString target = dst.filePath(name);
        if(fi.isDir()) {
            if(!copyLegacyDirectoryContents(QDir(fi.absoluteFilePath()), QDir(target), false)) {
                return false;
            }
        }else if(fi.isFile()) {
            if(!QFile::copy(fi.absoluteFilePath(), target) || QFileInfo(target).size() != fi.size()) {
                qWarning() << "Failed to migrate" << fi.absoluteFilePath();
                return false;
            }
#ifdef Q_OS_UNIX
            if((name.endsWith(QLatin1String(".cfg"), Qt::CaseInsensitive)
                || name.endsWith(QLatin1String(".db"), Qt::CaseInsensitive))
                && !QFile::setPermissions(target, QFileDevice::ReadOwner | QFileDevice::WriteOwner)) {
                return false;
            }
#endif
        }
    }
    return true;
}

enum class Migration { NotNeeded, Completed, Failed };

Migration migrateProfile(const QDir &src, const QDir &dst)
{
    if(src == dst || !src.exists() || hasProfile(dst) || dst.exists(migrationMarker)) {
        return Migration::NotNeeded;
    }
    if(!src.isReadable()) {
        return Migration::Failed;
    }
    if(!hasProfile(src)) {
        return Migration::NotNeeded;
    }
    const QString target = dst.absolutePath();
    // Staging within the source tree would recursively copy the staging directory itself.
    const QString relative = src.relativeFilePath(target);
    if(QDir::isRelativePath(relative) && !relative.startsWith(QLatin1String("../"))) {
        return Migration::Failed;
    }
    if(!QDir().mkpath(QFileInfo(target).absolutePath())) {
        return Migration::Failed;
    }
    // Keep the lock and staging directory beside the target so publication is a single rename.
    QLockFile lock(target + QStringLiteral(".migration.lock"));
    lock.setStaleLockTime(0); // A large migration may legitimately take more than 30 seconds.
    if(!lock.tryLock(10000)) {
        return Migration::Failed;
    }
    if(hasProfile(dst) || dst.exists(migrationMarker)) {
        return Migration::NotNeeded;
    }
    const auto entries = QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot;
    if(QFileInfo(target).isSymLink() || (dst.exists() && !dst.isEmpty(entries))) {
        qWarning() << "Refusing to replace an existing data directory" << target;
        return Migration::Failed;
    }
    QTemporaryDir stage(target + QStringLiteral(".migrate-XXXXXX"));
    if(!stage.isValid() || !copyLegacyDirectoryContents(src, QDir(stage.path()), true)) {
        return Migration::Failed;
    }
    // A missing, linked or unreadable profile file must not yield an incomplete profile.
    for(const QString &name : profileFiles) {
        if(src.exists(name) && !QFileInfo(stage.filePath(name)).isFile()) {
            return Migration::Failed;
        }
    }
    QSaveFile marker(stage.filePath(migrationMarker));
    const QByteArray record = src.absolutePath().toUtf8() + '\n'
        + QDateTime::currentDateTimeUtc().toString(Qt::ISODate).toUtf8() + '\n';
    if(!marker.open(QIODevice::WriteOnly) || marker.write(record) != record.size() || !marker.commit()) {
        return Migration::Failed;
    }
    // rmdir only accepts an empty directory. Never replace unrelated files in an existing target.
    QDir parent;
    if((dst.exists() && !parent.rmdir(target)) || !parent.rename(stage.path(), target)) {
        return Migration::Failed;
    }
    stage.setAutoRemove(false);
    return Migration::Completed;
}
}

bool QKxSetting::migrateLegacyDataDir(const QString &legacyDir, const QString &targetDir)
{
    return !legacyDir.isEmpty() && !targetDir.isEmpty()
        && migrateProfile(QDir(legacyDir), QDir(targetDir)) == Migration::Completed;
}

static QString prepareDataPath()
{
    const QByteArray overridePath = qgetenv(APPLICATION_DATA_PATH);
    if(!overridePath.isEmpty()) {
        const QString path = QDir::cleanPath(QString::fromUtf8(overridePath));
        return QDir().mkpath(path) ? path : QString();
    }
#if defined(Q_OS_WIN) || defined(Q_OS_MAC)
    QString base = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
#else
    QString base = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
#endif
    if(base.isEmpty()) {
        base = QStandardPaths::writableLocation(QStandardPaths::HomeLocation);
    }
    if(base.isEmpty()) {
        return QString();
    }
    const bool mobilePreview = QCoreApplication::applicationName() == QLatin1String("FOSTermMobile");
    QString dirName = mobilePreview ? QStringLiteral("FOSTermMobile") : QStringLiteral("FOSTerm");
    QString legacyApp = mobilePreview ? QStringLiteral("moterm") : QStringLiteral("woterm");
    QString legacyFolder = QStringLiteral("fosterm");
#ifdef QT_DEBUG
    dirName += QLatin1Char('d');
    if(!mobilePreview) {
        legacyApp += QLatin1Char('d');
    }
    legacyFolder += QLatin1Char('d');
#endif
    const QString target = QDir(base).filePath(dirName);
    QStringList roots{base};
#ifdef Q_OS_MAC
    const QString config = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
    if(!config.isEmpty() && config != base) {
        roots << config;
    }
#endif
    for(const QString &root : roots) {
        const QString legacy = QDir(root).filePath(QStringLiteral("aoyiduo/%1/%2").arg(legacyApp, legacyFolder));
        const Migration result = migrateProfile(QDir(legacy), QDir(target));
        if(result == Migration::Failed) {
            qCritical() << "Cannot migrate profile from" << legacy << "to" << target;
            return QString();
        }
        if(result == Migration::Completed) {
            qInfo() << "FOSTerm migrated legacy user data from" << legacy << "to" << target;
            break;
        }
    }
    if(!QDir().mkpath(target)) {
        return QString();
    }
    qputenv(APPLICATION_DATA_PATH, target.toUtf8());
    return target;
}

QString QKxSetting::applicationDataPath()
{
    static const QString userDataPath = prepareDataPath();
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
