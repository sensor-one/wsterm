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

#include "qwosetting.h"
#include "qwocommanddispatch.h"
#include "qkxmessagebox.h"

#include <QSettings>
#include <QMessageBox>
#include <cstdlib>
#include <QApplication>
#include <QDir>
#include <QStandardPaths>
#include <QProcess>
#include <QTranslator>
#include <QLocale>
#include <QFileInfo>
#include <QFile>
#include <QPixmap>

#include "qwoutils.h"
#include "qwoupdatepolicy.h"


QWoSetting::QWoSetting(QObject *parent)
    : QKxSetting(parent)
{

}

void QWoSetting::requireDataDirectory()
{
    // Run before any settings, logging or database initialization, including the tunnel daemon.
    if(applicationDataPath().isEmpty()) {
        // The configured translator cannot be loaded until the profile is ready.
        const QString message = QLocale::system().language() == QLocale::Chinese
            ? QStringLiteral("无法创建或迁移数据目录，原始数据已保留。请关闭其他 FOSTerm 实例，"
                             "检查目录权限、已有文件和磁盘剩余空间，再重新启动以重试。")
            : QStringLiteral("Could not prepare or migrate your data directory. Your original data was preserved. "
                             "Close other FOSTerm instances, check directory permissions, existing files and free "
                             "disk space, then restart to retry.");
        QMessageBox::critical(nullptr, QStringLiteral("FOSTerm"), message);
        std::exit(EXIT_FAILURE);
    }
}

QString QWoSetting::ftpTaskPath()
{
    return specialFilePath("ftp");
}

QString QWoSetting::identityFilePath()
{
    return specialFilePath("identify");
}

QString QWoSetting::historyFilePath()
{
    return specialFilePath("history");
}

QString QWoSetting::examplePath()
{
    static QString path = QDir::cleanPath(QApplication::applicationDirPath()+"/../example/");
    return QDir::cleanPath(path);
}

QString QWoSetting::privatePath()
{
    static QString path = QDir::cleanPath(QApplication::applicationDirPath()+"/../private/");
    return path;
}

QString QWoSetting::playbooksPath()
{
    static QString path = QDir::cleanPath(privatePath() + "/playbooks/");
    return path;
}

QString QWoSetting::customPlaybooksPath()
{
    return QWoSetting::value("Playbooks/customPath").toString();
}

void QWoSetting::setCustomPlaybooksPath(const QString &path)
{
    QWoSetting::setValue("Playbooks/customPath", path);
}

QString QWoSetting::privateLanguagesPath()
{
    static QString path = QDir::cleanPath(privatePath() + "/languages/");
    return path;
}

QString QWoSetting::sshServerFilePath()
{
    QString path;
    path = QWoSetting::value("ssh/serverList", "").toString();
    if(!QFile::exists(path)) {
        path = QDir::cleanPath(QWoSetting::applicationDataPath() + "/servers.conf");
        path = QDir::toNativeSeparators(path);
        return path;
    }
    return path;
}

QString QWoSetting::sshServerDbPath()
{
    QString path;
    path = QWoSetting::value("ssh/serverDb", "").toString();
    if(!QFile::exists(path)) {
        path = QDir::cleanPath(QWoSetting::applicationDataPath() + "/server.db");
        path = QDir::toNativeSeparators(path);
        return path;
    }
    return path;
}

QString QWoSetting::sftpTaskDbPath()
{
    QString path;
    path = QWoSetting::value("sftp/taskDb", "").toString();
    if(!QFile::exists(path)) {
        path = QDir::cleanPath(QWoSetting::applicationDataPath() + "/sftpTask.db");
        path = QDir::toNativeSeparators(path);
        return path;
    }
    return path;
}

QString QWoSetting::sftpTaskLogPath()
{
    QString path;
    path = QWoSetting::value("sftp/taskLog", "").toString();
    if(!QFile::exists(path)) {
        path = QWoSetting::ensurePath("sftpLog");
        path = QDir::cleanPath(path);
        path = QDir::toNativeSeparators(path);
        return path;
    }
    return path;
}

QString QWoSetting::tempPath()
{
    QString path;
    path = QWoSetting::value("woterm/temp", "").toString();
    if(!QFile::exists(path)) {
        path = QWoSetting::ensurePath("temp");
        path = QDir::cleanPath(path);
        path = QDir::toNativeSeparators(path);
        return path;
    }
    return path;
}

QString QWoSetting::customFontPath()
{
    QString path = QWoSetting::ensurePath("font");
    path = QDir::cleanPath(path);
    path = QDir::toNativeSeparators(path);
    return path;
}

QString QWoSetting::customKeytabPath()
{
    QString path = QWoSetting::ensurePath("keytab");
    path = QDir::cleanPath(path);
    path = QDir::toNativeSeparators(path);
    return path;
}

QString QWoSetting::sftpCachePath()
{
    QString path = QWoSetting::ensurePath("sftpCache");
    path = QDir::cleanPath(path);
    path = QDir::toNativeSeparators(path);
    return path;
}

QString QWoSetting::sftpViewPath()
{
    QString path = QWoSetting::ensurePath("sftpView");
    path = QDir::cleanPath(path);
    path = QDir::toNativeSeparators(path);
    return path;
}

QString QWoSetting::fileIconCachePath()
{
    QString path;
    path = QWoSetting::ensurePath("fileIcon");
    if(!QFile::exists(path)) {
        return "";
    }
    return path;
}

QString QWoSetting::downloadPath()
{
    QString path;
    path = QWoSetting::value("sftp/downloadPath", "").toString();
    if(!QFile::exists(path)) {
        return "";
    }
    return path;
}

void QWoSetting::setDownloadPath(const QString &path)
{
    QWoSetting::setValue("sftp/downloadPath", path);
}

QString QWoSetting::lastJsLoadPath()
{
    QString path;
    path = QWoSetting::value("js/last", "").toString();
    if(!QFile::exists(path)) {
        return "";
    }
    return path;
}

void QWoSetting::setLastJsLoadPath(const QString &path)
{
    QWoSetting::setValue("js/last", path);
}

QMap<QString, QString> QWoSetting::allLanguages()
{
    static QMap<QString, QString> langs;
    if(langs.isEmpty()) {
        QDir dir(privateLanguagesPath());
        QFileInfoList lsfi = dir.entryInfoList(QStringList("*.qm"), QDir::Files, QDir::Name);
        for(int i = 0;i < lsfi.length(); i++) {
            const QFileInfo& fi = lsfi.at(i);
            QString path = fi.absoluteFilePath();
            QString type = QWoSetting::languageName(path);
            if(!type.isEmpty()){
                langs.insert(type, fi.fileName());
            }else{
                QKxMessageBox::warning(nullptr, "warning", QString("The language file has no name:%1").arg(path));
            }
        }
    }
    return langs;
}

QString QWoSetting::languageTypeAsBCP47Field()
{
    QString name = QWoSetting::languageFileName();
    if(name.length() < 5) {
        return "en";
    }
    QString bcp47Field = name.mid(name.length() - 5, 2);
    return bcp47Field;
}

QStringList QWoSetting::allLanguageNames()
{
    QMap<QString, QString> langs = allLanguages();
    return langs.keys();
}

QString QWoSetting::languagePath(const QString &name)
{
    QMap<QString, QString> langs = allLanguages();
    return langs.value(name);
}

QString QWoSetting::languageName(const QString &path)
{
    QTranslator translator;
    translator.load(path);
    return translator.translate("English", "English");
}

QString QWoSetting::languageFileName()
{
    QString name = QWoSetting::value("language/fileName").toString();
    int pos = name.lastIndexOf('/');
    if(pos > 0) {
        name = name.mid(pos+1);
    }
    if(name.isEmpty()) {
        if(QLocale::system().language() == QLocale::Chinese) {
            if(QFileInfo::exists(privateLanguagesPath() + "/woterm_zh.qm")) {
                return QString("woterm_zh.qm");
            }
        }
        return QString("woterm_en.qm");
    }
    return name;
}

QString QWoSetting::absoluteLanguageFilePath()
{
    return privateLanguagesPath() + "/" + languageFileName();
}

void QWoSetting::setLanguageFileName(const QString &lang)
{
    QWoSetting::setValue("language/fileName", lang);
}

bool QWoSetting::isChineseLanguageFile()
{
    QString fileName = languageFileName();
    return fileName.endsWith("_zh.qm");
}

QString QWoSetting::lastBackupPath()
{
    return value("backup/path", "").toString();
}

void QWoSetting::setLastBackupPath(const QString &path)
{
    setValue("backup/path", path);
}

bool QWoSetting::shouldReportLicense()
{
    QDate dt = value("license/report").toDate();
    if(!dt.isValid()) {
        return true;
    }
    QDate today = QDate::currentDate();
    return today >= dt;
}

void QWoSetting::setIgnoreTodayReportLicense()
{
    QDate dt = QDate::currentDate();
    dt = dt.addDays(1);
    setValue("license/report", dt);
}

bool QWoSetting::isAlwayFreeVersion()
{
    return value("upgrade/alwayFreeVersion", false).toBool();
}

void QWoSetting::setAlwayFreeVersion(bool on)
{
    setValue("upgrade/alwayFreeVersion", on);
}

bool QWoSetting::shouldPopupUpgradeUltimate()
{
    QDate dt = value("upgrade/ultimate").toDate();
    if(!dt.isValid()) {
        return true;
    }
    QDate today = QDate::currentDate();
    return today >= dt;
}

void QWoSetting::setIgnoreTodayUpgradeUltimate()
{
    QDate dt = QDate::currentDate();
    dt = dt.addDays(1);
    setValue("upgrade/ultimate", dt);
}

bool QWoSetting::shouldPopupUpgradeVersionMessage(const QString &ver)
{
    QString verHit = value("upgrade/version").toString();
    if(verHit != ver) {
        return true;
    }
    bool skip = value("upgrade/skip", false).toBool();
    if(skip) {
        return false;
    }
    QDate dt = value("upgrade/date").toDate();
    if(!dt.isValid()) {
        return true;
    }
    QDate today = QDate::currentDate();
    return today >= dt;
}

void QWoSetting::setNextUpgradeVersionDate(const QString& ver, const QDate &dt)
{
    setValue("upgrade/version", ver);
    setValue("upgrade/date", dt);
    remove("upgrade/skip");
}

void QWoSetting::setIgnoreTodayUpgradeVersion(const QString &ver)
{
    QDate dt = QDate::currentDate();
    dt = dt.addDays(1);
    setNextUpgradeVersionDate(ver, dt);
}

void QWoSetting::setSkipThisVersion(const QString &ver)
{
    setValue("upgrade/version", QWoUpdatePolicy::normalizeVersion(ver));
    setValue("upgrade/skip", true);
    remove("upgrade/date");
}

bool QWoSetting::isVersionSkipped(const QString &ver)
{
    const QString norm = QWoUpdatePolicy::normalizeVersion(ver);
    if(norm.isEmpty()) {
        return false;
    }
    const QString skipped = QWoUpdatePolicy::normalizeVersion(value("upgrade/version").toString());
    return value("upgrade/skip", false).toBool() && skipped == norm;
}

void QWoSetting::clearSkipThisVersion()
{
    remove("upgrade/skip");
    remove("upgrade/version");
    remove("upgrade/date");
}

QString QWoSetting::updateFeedUrl()
{
    return value("upgrade/feedUrl").toString().trimmed();
}

void QWoSetting::setUpdateFeedUrl(const QString &url)
{
    const QString trimmed = url.trimmed();
    if(trimmed.isEmpty()) {
        remove("upgrade/feedUrl");
    } else {
        setValue("upgrade/feedUrl", trimmed);
    }
}

QString QWoSetting::effectiveUpdateFeedUrl()
{
    const QString userUrl = updateFeedUrl();
    if(!userUrl.isEmpty()) {
        return userUrl;
    }
    const QString fileUrl = QWoUpdatePolicy::readFeedUrlFromConfigFile(QCoreApplication::applicationDirPath());
    if(!fileUrl.isEmpty()) {
        return fileUrl;
    }
    return QWoUpdatePolicy::defaultFeedUrl();
}

bool QWoSetting::autoCheckUpdateOnStartup()
{
    return value("upgrade/autoCheckOnStartup", true).toBool();
}

void QWoSetting::setAutoCheckUpdateOnStartup(bool on)
{
    setValue("upgrade/autoCheckOnStartup", on);
}

bool QWoSetting::isListModel(const QString &where)
{
    return value("sessionList/"+where, false).toBool();
}

void QWoSetting::setListModel(const QString &where, bool isList)
{
    setValue("sessionList/"+where, isList);
}


QString QWoSetting::adminPassword()
{
    QByteArray enkey = value("admin/password", QByteArray()).toByteArray();
    if(enkey.isEmpty()) {
        return QByteArray();
    }
    QByteArray pass = QWoUtils::aesDecrypt(enkey, "WoTerm@2022-11-6");
    return QString::fromUtf8(pass);
}

void QWoSetting::setAdminPassword(const QString &pass)
{
    if(pass.isEmpty()) {
        return;
    }
    QByteArray enkey = QWoUtils::aesEncrypt(pass.toUtf8(), "WoTerm@2022-11-6");
    setValue("admin/password", enkey);
}

QStringList QWoSetting::sessionsGroupExpand(const QString& where)
{
    return value("admin/sessionGroupExpand"+where).toStringList();
}

void QWoSetting::setSessionsGroupExpand(const QString& where, const QStringList &expands)
{
    setValue("admin/sessionGroupExpand"+where, expands);
}

bool QWoSetting::startupByAdmin()
{
    return value("admin/startup", false).toBool();
}

void QWoSetting::setStartupByAdmin(bool on)
{
    setValue("admin/startup", on);
}

bool QWoSetting::allowOtherHostConnectToTunnel()
{
    return value("admin/connectToTunnel", false).toBool();
}

void QWoSetting::setAllowOtherHostConnectToTunnel(bool on)
{
    setValue("admin/connectToTunnel", on);
}

bool QWoSetting::tunnelRunAsDaemon()
{
    return value("admin/tunnelAsDaemon", false).toBool();
}

void QWoSetting::setTunnelRunAsDaemon(bool on)
{
    setValue("admin/tunnelAsDaemon", on);
}

bool QWoSetting::lookupPasswordByAdmin()
{
    return value("admin/lookupPassword", false).toBool();
}

void QWoSetting::setLookupPasswordByAdmin(bool on)
{
    setValue("admin/lookupPassword", on);
}

bool QWoSetting::localTerminalOnAppStart()
{
    return value("admin/terminalAutoStart", false).toBool();
}

void QWoSetting::setLocalTerminalOnAppStart(bool on)
{
    setValue("admin/terminalAutoStart", on);
}

int QWoSetting::windownOpacity()
{
    return value("window/opacity", 80).toInt();
}

void QWoSetting::setWindowOpacity(int level)
{
    setValue("window/opacity", level);
}

bool QWoSetting::windownOpacityEnable()
{
    return value("window/opacityEnable", false).toBool();
}

void QWoSetting::setWindowOpacityEnable(bool on)
{
    setValue("window/opacityEnable", on);
}

bool QWoSetting::allowToSetWindowOpacity()
{
    return value("admin/allowOpacity", false).toBool();
}

void QWoSetting::setAllowToSetWindowOpacity(bool on)
{
    setValue("admin/allowOpacity", on);
}

bool QWoSetting::allowToUseExternalIdentityFiles()
{
    return value("admin/allowExternalKeys", true).toBool();
}

void QWoSetting::setAllowToUseExternalIdentityFiles(bool on)
{
    setValue("admin/allowExternalKeys", on);
}

bool QWoSetting::enableUserHomeIdentityFiles()
{
    return value("admin/userHomeIdentityFiles", true).toBool();
}

void QWoSetting::setEnableUserHomeIdentityFiles(bool on)
{
    setValue("admin/userHomeIdentityFiles", on);
}

bool QWoSetting::enableLocalSshAgent()
{
    return value("admin/localSshAgent", true).toBool();
}

void QWoSetting::setEnableLocalSshAgent(bool on)
{
    setValue("admin/localSshAgent", on);
}

bool QWoSetting::enableRemoteSshAgent()
{
    return value("admin/remoteSshAgent", false).toBool();
}

void QWoSetting::setEnableRemoteSshAgent(bool on)
{
    setValue("admin/remoteSshAgent", on);
}

QString QWoSetting::remoteSshAgentAddress()
{
    return value("admin/remoteSshAgentAddress", "127.0.0.1:1200").toString();
}

void QWoSetting::setRemoteSshAgentAddress(const QString &addr)
{
    setValue("admin/remoteSshAgentAddress", addr);
}

QString QWoSetting::lastLocalSshAgentAddress()
{
    return value("admin/localSshAgentAddress", "").toString();
}

void QWoSetting::setLastLocalSshAgentAddress(const QString& addr)
{
    setValue("admin/localSshAgentAddress", addr);
}

QByteArray QWoSetting::sshAuthSockDefault()
{
#ifdef Q_OS_WIN
    return "\\\\.\\pipe\\openssh-ssh-agent";
    // windows like pipe: \\.\\pipe\\openssh-ssh-agent
#else
    return qgetenv("SSH_AUTH_SOCK");
    // unix socket: **.sock.
#endif
}

bool QWoSetting::allowSftpToOpenFile()
{
    return value("admin/sftpOpenFile", true).toBool();
}

void QWoSetting::setAllowSftpToOpenFile(bool on)
{
    setValue("admin/sftpOpenFile", on);
}

bool QWoSetting::autoConnectSftpPanel()
{
    return value("sftp/autoConnectSidePanel", false).toBool();
}

void QWoSetting::setAutoConnectSftpPanel(bool on)
{
    setValue("sftp/autoConnectSidePanel", on);
}

bool QWoSetting::serialportOnAppStart()
{
    return value("admin/serialportAutoStart", false).toBool();
}

void QWoSetting::setSerialportOnAppStart(bool on)
{
    setValue("admin/serialportAutoStart", on);
}

QVariantMap QWoSetting::localShell()
{
    QString val = QWoSetting::value("property/localShell").toString();
    QVariantMap mdata = QWoUtils::qBase64ToVariant(val).toMap();
    return mdata;
}

void QWoSetting::setLocalShell(const QVariantMap &dm)
{
    QString v = QWoUtils::qVariantToBase64(dm);
    QWoSetting::setValue("property/localShell", v);
}

QVariantMap QWoSetting::serialPort()
{
    QString val = QWoSetting::value("property/serialPort").toString();
    QVariantMap mdata = QWoUtils::qBase64ToVariant(val).toMap();
    return mdata;
}

void QWoSetting::setSerialPort(const QVariantMap &dm)
{
    QString v = QWoUtils::qVariantToBase64(dm);
    QWoSetting::setValue("property/serialPort", v);
}

QVariantMap QWoSetting::rdpDefault()
{
    // Single source of truth for RDP default parameters shared by Settings UI, Windows native RDP, and fallback RDP.
    QVariantMap defaults = WoCommandDispatch::defaultRdpSettings();

    QString val = QWoSetting::value("property/rdpDefault").toString();
    QVariantMap saved = QWoUtils::qBase64ToVariant(val).toMap();
    for(auto it = saved.constBegin(); it != saved.constEnd(); ++it) {
        defaults.insert(it.key(), it.value());
    }
    return defaults;
}

void QWoSetting::setRdpDefault(const QVariantMap &dm)
{
    QString v = QWoUtils::qVariantToBase64(dm);
    QWoSetting::setValue("property/rdpDefault", v);
}

QVariantMap QWoSetting::vncDefault()
{
    QString val = QWoSetting::value("property/vncDefault").toString();
    QVariantMap mdata = QWoUtils::qBase64ToVariant(val).toMap();
    return mdata;
}

void QWoSetting::setVncDefault(const QVariantMap &dm)
{
    QString v = QWoUtils::qVariantToBase64(dm);
    QWoSetting::setValue("property/vncDefault", v);
}

QVariantMap QWoSetting::ttyDefault()
{
    QString val = QWoSetting::value("property/ttyDefault").toString();
    QVariantMap mdata = QWoUtils::qBase64ToVariant(val).toMap();
    // Global TTY defaults must never force sessionMouseOverride=true; otherwise
    // new sessions merged with ttyDefault() ignore global mouse settings in System Options.
    mdata.remove("sessionMouseOverride");
    return mdata;
}

void QWoSetting::setTtyDefault(const QVariantMap &dm)
{
    QVariantMap clean = dm;
    clean.remove("sessionMouseOverride");
    QString v = QWoUtils::qVariantToBase64(clean);
    QWoSetting::setValue("property/ttyDefault", v);
}

bool QWoSetting::tunnelMultiplex()
{
    return QWoSetting::value("tunnel/multiplexEnabled", true).toBool();
}

void QWoSetting::setTunnelMultiplex(bool on)
{
    QWoSetting::setValue("tunnel/multiplexEnabled", on);
}

int QWoSetting::tunnelMultiplexMaxCount()
{
    return QWoSetting::value("tunnel/multiplexCount", 1).toInt();
}

void QWoSetting::setTunnelMultipleMaxCount(int cnt)
{
    QWoSetting::setValue("tunnel/multiplexCount", cnt);
}

QString QWoSetting::terminalBackgroundImage()
{
    return QWoSetting::value("terminal/backgroundImage").toString();
}

void QWoSetting::setTerminalBackgroundImage(const QString &path)
{
    QWoSetting::setValue("terminal/backgroundImage", path);
}

int QWoSetting::terminalBackgroundImageAlpha()
{
    return QWoSetting::value("terminal/backgroundImageAlpha", 128).toInt();
}

void QWoSetting::setTerminalBackgroundImageAlpha(int v)
{
    QWoSetting::setValue("terminal/backgroundImageAlpha", v);
}

bool QWoSetting::terminalBackgroundImageEdgeSmooth()
{
    return QWoSetting::value("terminal/backgroundImageEdgeSmooth", true).toBool();
}

void QWoSetting::setTerminalBackgroundImageEdgeSmooth(bool v)
{
    QWoSetting::setValue("terminal/backgroundImageEdgeSmooth", v);
}

QString QWoSetting::terminalBackgroundImagePosition()
{
    return QWoSetting::value("terminal/backgroundImagePosition", "000010000").toString();
}

void QWoSetting::setTerminalBackgroundImagePosition(const QString &pos)
{
    QWoSetting::setValue("terminal/backgroundImagePosition", pos);
}

QStringList QWoSetting::favoriteSessions()
{
    return QWoSetting::value("sessionManager/favorites").toStringList();
}

void QWoSetting::setFavoriteSessions(const QStringList &names)
{
    QWoSetting::setValue("sessionManager/favorites", names);
}

bool QWoSetting::isFavoriteSession(const QString &name)
{
    return favoriteSessions().contains(name);
}

void QWoSetting::toggleFavoriteSession(const QString &name)
{
    if(name.isEmpty()) {
        return;
    }
    QStringList favs = favoriteSessions();
    if(favs.contains(name)) {
        favs.removeAll(name);
    }else{
        favs.prepend(name);
    }
    setFavoriteSessions(favs);
}

QVariantList QWoSetting::quickConnectHistory()
{
    return QWoSetting::value("quickConnect/history").toList();
}

void QWoSetting::addQuickConnectHistory(const QVariantMap &entry)
{
    if(entry.isEmpty()) {
        return;
    }
    QVariantList list = quickConnectHistory();
    QString proto = entry.value("protocol").toString();
    QString host = entry.value("host").toString();
    int port = entry.value("port").toInt();
    QString user = entry.value("user").toString();
    QString serialPort = entry.value("serialPort").toString();

    for(int i = list.size() - 1; i >= 0; --i) {
        QVariantMap item = list.at(i).toMap();
        if(item.value("protocol").toString() == proto
                && item.value("host").toString() == host
                && item.value("port").toInt() == port
                && item.value("user").toString() == user
                && item.value("serialPort").toString() == serialPort) {
            list.removeAt(i);
        }
    }
    QVariantMap safeEntry = entry;
    safeEntry.remove("password");
    list.prepend(safeEntry);
    while(list.size() > 30) {
        list.removeLast();
    }
    QWoSetting::setValue("quickConnect/history", list);
}

void QWoSetting::clearQuickConnectHistory()
{
    QWoSetting::setValue("quickConnect/history", QVariantList());
}

bool QWoSetting::quickConnectSaveByDefault()
{
    return QWoSetting::value("quickConnect/saveByDefault", false).toBool();
}

void QWoSetting::setQuickConnectSaveByDefault(bool on)
{
    QWoSetting::setValue("quickConnect/saveByDefault", on);
}

bool QWoSetting::showSessionManagerOnStartup()
{
    return QWoSetting::value("sessionManager/showOnStartup", true).toBool();
}

void QWoSetting::setShowSessionManagerOnStartup(bool on)
{
    QWoSetting::setValue("sessionManager/showOnStartup", on);
}

bool QWoSetting::rightClickDirectPaste()
{
    return QWoSetting::value("input/rightClickDirectPaste", false).toBool();
}

void QWoSetting::setRightClickDirectPaste(bool on)
{
    QWoSetting::setValue("input/rightClickDirectPaste", on);
}

bool QWoSetting::autoCopyOnSelect()
{
    return QWoSetting::value("input/autoCopyOnSelect", true).toBool();
}

void QWoSetting::setAutoCopyOnSelect(bool on)
{
    QWoSetting::setValue("input/autoCopyOnSelect", on);
}

bool QWoSetting::confirmMultiLinePaste()
{
    return QWoSetting::value("term/confirmMultiLinePaste", true).toBool();
}

void QWoSetting::setConfirmMultiLinePaste(bool on)
{
    QWoSetting::setValue("term/confirmMultiLinePaste", on);
}

int QWoSetting::multiLinePasteLineDelayMs()
{
    return qBound(0, QWoSetting::value("term/multiLinePasteLineDelayMs", 0).toInt(), 5000);
}

void QWoSetting::setMultiLinePasteLineDelayMs(int ms)
{
    QWoSetting::setValue("term/multiLinePasteLineDelayMs", qBound(0, ms, 5000));
}

QString QWoSetting::tuiMouseRightClickMode()
{
    return QWoSetting::value("input/tuiMouseRightClickMode", QStringLiteral("paste_middle_menu")).toString();
}

void QWoSetting::setTuiMouseRightClickMode(const QString &mode)
{
    QWoSetting::setValue("input/tuiMouseRightClickMode", mode);
}

int QWoSetting::tabHoverSwitchDelayMs()
{
    int ms = QWoSetting::value("input/tabHoverSwitchDelayMs", 0).toInt();
    return qBound(0, ms, 5000);
}

void QWoSetting::setTabHoverSwitchDelayMs(int ms)
{
    QWoSetting::setValue("input/tabHoverSwitchDelayMs", qBound(0, ms, 5000));
}

bool QWoSetting::tabOutputActivityHighlight()
{
    return QWoSetting::value("ui/tabOutputActivityHighlight", true).toBool();
}

void QWoSetting::setTabOutputActivityHighlight(bool on)
{
    QWoSetting::setValue("ui/tabOutputActivityHighlight", on);
}

QString QWoSetting::tabOutputActivityStyle()
{
    return QWoSetting::value("ui/tabOutputActivityStyle", QStringLiteral("blue")).toString();
}

void QWoSetting::setTabOutputActivityStyle(const QString &style)
{
    QWoSetting::setValue("ui/tabOutputActivityStyle", style.trimmed().isEmpty() ? QStringLiteral("blue") : style.trimmed());
}

QString QWoSetting::tabDoubleClickAction()
{
    const QString a = QWoSetting::value("ui/tabDoubleClickAction", QStringLiteral("none")).toString().trimmed().toLower();
    if(a == QLatin1String("duplicate") || a == QLatin1String("close")) {
        return a;
    }
    return QStringLiteral("none");
}

void QWoSetting::setTabDoubleClickAction(const QString &action)
{
    const QString a = action.trimmed().toLower();
    if(a == QLatin1String("duplicate") || a == QLatin1String("close")) {
        QWoSetting::setValue("ui/tabDoubleClickAction", a);
    }else{
        QWoSetting::setValue("ui/tabDoubleClickAction", QStringLiteral("none"));
    }
}

bool QWoSetting::restoreTabsOnStartup()
{
    return QWoSetting::value("startup/restoreTabs", true).toBool();
}

void QWoSetting::setRestoreTabsOnStartup(bool on)
{
    QWoSetting::setValue("startup/restoreTabs", on);
    if(!on) {
        QWoSetting::remove("startup/lastTabs");
        QWoSetting::remove("startup/lastActiveTabIndex");
    }
}

QString QWoSetting::appIconStyle()
{
    return QWoSetting::value("ui/appIconStyle", QStringLiteral("default")).toString();
}

void QWoSetting::setAppIconStyle(const QString &style)
{
    QWoSetting::setValue("ui/appIconStyle", style.trimmed().isEmpty() ? QStringLiteral("default") : style.trimmed());
}

int QWoSetting::uiFontSize()
{
    return qBound(8, QWoSetting::value("ui/fontSizePt", 9).toInt(), 14);
}

void QWoSetting::setUiFontSize(int pt)
{
    QWoSetting::setValue("ui/fontSizePt", qBound(8, pt, 14));
}

QString QWoSetting::appIconResourcePath(const QString &style)
{
    const QString key = style.trimmed().isEmpty() ? appIconStyle() : style.trimmed();
    if(key == QLatin1String("eclipse")) {
        return QStringLiteral(":/woterm/resource/images/appicon_eclipse.png");
    }
    if(key == QLatin1String("warp")) {
        return QStringLiteral(":/woterm/resource/images/appicon_warp.png");
    }
    return QStringLiteral(":/woterm/resource/images/woterm.png");
}

QString QWoSetting::appIconIcoResourcePath(const QString &style)
{
    const QString key = style.trimmed().isEmpty() ? appIconStyle() : style.trimmed();
    if(key == QLatin1String("eclipse")) {
        return QStringLiteral(":/woterm/resource/images/appicon_eclipse.ico");
    }
    if(key == QLatin1String("warp")) {
        return QStringLiteral(":/woterm/resource/images/appicon_warp.ico");
    }
    return QStringLiteral(":/woterm/resource/woterm.ico");
}

QString QWoSetting::ensureAppIconIcoFile(const QString &style)
{
    QString key = style.trimmed().isEmpty() ? appIconStyle() : style.trimmed();
    if(key != QLatin1String("eclipse") && key != QLatin1String("warp")) {
        key = QStringLiteral("default");
    }
    const QString resPath = appIconIcoResourcePath(key);
    QFile res(resPath);
    if(!res.open(QIODevice::ReadOnly)) {
        return QString();
    }
    const QByteArray bytes = res.readAll();
    res.close();
    if(bytes.isEmpty()) {
        return QString();
    }

    const QString dirPath = QDir::cleanPath(applicationDataPath() + QStringLiteral("/icons"));
    QDir dir;
    if(!dir.exists(dirPath)) {
        dir.mkpath(dirPath);
    }
    const QString dstPath = QDir::cleanPath(dirPath + QStringLiteral("/appicon_") + key + QStringLiteral(".ico"));
    QFileInfo fi(dstPath);
    if(!fi.exists() || fi.size() != bytes.size()) {
        QFile out(dstPath);
        if(out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            out.write(bytes);
            out.close();
        }
    }
    return QFile::exists(dstPath) ? QDir::toNativeSeparators(dstPath) : QString();
}

QIcon QWoSetting::appWindowIcon(const QString &style)
{
    const QString pngPath = appIconResourcePath(style);
    QPixmap base(pngPath);
    if(base.isNull()) {
        return QIcon(pngPath);
    }
    QIcon icon;
    static const int kSizes[] = {16, 24, 32, 48, 64, 128, 256};
    for(int i = 0; i < static_cast<int>(sizeof(kSizes) / sizeof(kSizes[0])); ++i) {
        const int sz = kSizes[i];
        icon.addPixmap(base.scaled(sz, sz, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    }
    return icon;
}

bool QWoSetting::outputHighlightEnabled()
{
    return QWoSetting::value("terminal/outputHighlight", true).toBool();
}

void QWoSetting::setOutputHighlightEnabled(bool on)
{
    QWoSetting::setValue("terminal/outputHighlight", on);
}

bool QWoSetting::termAutoCompleteEnabled()
{
    return QWoSetting::value("terminal/autoComplete", true).toBool();
}

void QWoSetting::setTermAutoCompleteEnabled(bool on)
{
    QWoSetting::setValue("terminal/autoComplete", on);
}

QStringList QWoSetting::windTermSidePanels(bool rightSide)
{
    const QString key = rightSide ? QStringLiteral("windterm/rightPanels") : QStringLiteral("windterm/leftPanels");
    QVariant v = QWoSetting::value(key);
    if(!v.isValid()) {
        return rightSide ? QStringList{QStringLiteral("sftp")} : QStringList{QStringLiteral("sessions")};
    }
    return v.toStringList();
}

void QWoSetting::setWindTermSidePanels(bool rightSide, const QStringList &panels)
{
    const QString key = rightSide ? QStringLiteral("windterm/rightPanels") : QStringLiteral("windterm/leftPanels");
    QWoSetting::setValue(key, panels);
}

QString QWoSetting::windTermActiveSidePanel(bool rightSide)
{
    const QString key = rightSide ? QStringLiteral("windterm/rightActivePanel") : QStringLiteral("windterm/leftActivePanel");
    return QWoSetting::value(key).toString();
}

void QWoSetting::setWindTermActiveSidePanel(bool rightSide, const QString &panelId)
{
    const QString key = rightSide ? QStringLiteral("windterm/rightActivePanel") : QStringLiteral("windterm/leftActivePanel");
    QWoSetting::setValue(key, panelId);
}

bool QWoSetting::perTabSidebarState()
{
    return QWoSetting::value("ui/perTabSidebarState", false).toBool();
}

void QWoSetting::setPerTabSidebarState(bool on)
{
    QWoSetting::setValue("ui/perTabSidebarState", on);
}

int QWoSetting::quickCommandButtonWidth()
{
    int w = QWoSetting::value("quickCommandBar/buttonWidth", 0).toInt();
    if(w <= 0) {
        return 0;
    }
    return qBound(24, w, 300);
}

void QWoSetting::setQuickCommandButtonWidth(int widthPx)
{
    if(widthPx <= 0) {
        QWoSetting::setValue("quickCommandBar/buttonWidth", 0);
    }else{
        QWoSetting::setValue("quickCommandBar/buttonWidth", qBound(24, widthPx, 300));
    }
}

bool QWoSetting::quickCommandButtonFixedWidth()
{
    return QWoSetting::value("quickCommandBar/buttonFixedWidth", false).toBool();
}

void QWoSetting::setQuickCommandButtonFixedWidth(bool fixed)
{
    QWoSetting::setValue("quickCommandBar/buttonFixedWidth", fixed);
}

QString QWoSetting::defaultShortcut(const QString &actionId)
{
    static const QMap<QString, QString> kDefaults = {
        {"termPaste",          "Ctrl+V"},
        {"termCopy",           "Ctrl+Shift+C"},
        {"selectAll",          "Ctrl+Shift+A"},
        {"copyAll",            ""},
        {"findInTerm",         "Ctrl+Shift+F"},
        {"clearAll",           "Ctrl+Shift+K"},
        {"clearScreen",        ""},
        {"clearHistory",       ""},
        {"resetTermSize",      ""},
        {"nextTab",            "Ctrl+Tab"},
        {"prevTab",            "Ctrl+Shift+Tab"},
        {"duplicateTab",       "Ctrl+Shift+D"},
        {"closeTab",           "Ctrl+Shift+W"},
        {"splitVertical",      ""},
        {"splitHorizontal",    ""},
        {"sessionOptions",     "Alt+O"},
        {"sessionManager",     "Alt+S"},
        {"quickConnect",       "Alt+Q"},
        {"newSession",         "Alt+N"},
        {"localShell",         "Alt+L"},
        {"reconnectSession",   "Alt+R"},
        {"disconnectSession",  ""},
        {"openSftp",           "Alt+P"},
        {"logSession",         ""},
        {"toggleCmdInput",     "Ctrl+Shift+I"},
        {"toggleQuickCmdBar",  ""},
        {"toggleLeftSidebar",  ""},
        {"toggleRightSidebar", ""},
        {"zoomIn",             "Ctrl+="},
        {"zoomOut",            "Ctrl+-"},
        {"zoomReset",          "Ctrl+0"},
        {"fullScreen",         "F11"}
    };
    return kDefaults.value(actionId);
}

QKeySequence QWoSetting::customShortcut(const QString &actionId)
{
    QString key = QString("shortcuts/%1").arg(actionId);
    QVariant v = QWoSetting::value(key);
    if(!v.isValid()) {
        return QKeySequence::fromString(defaultShortcut(actionId), QKeySequence::PortableText);
    }
    return QKeySequence::fromString(v.toString(), QKeySequence::PortableText);
}

void QWoSetting::setCustomShortcut(const QString &actionId, const QKeySequence &seq)
{
    QString key = QString("shortcuts/%1").arg(actionId);
    QWoSetting::setValue(key, seq.toString(QKeySequence::PortableText));
}

void QWoSetting::resetCustomShortcuts()
{
    static const QStringList kIds = {
        "termPaste", "termCopy", "selectAll", "copyAll", "findInTerm",
        "clearAll", "clearScreen", "clearHistory", "resetTermSize",
        "nextTab", "prevTab", "duplicateTab", "closeTab",
        "splitVertical", "splitHorizontal",
        "sessionOptions", "sessionManager", "quickConnect",
        "newSession", "localShell", "reconnectSession", "disconnectSession",
        "openSftp", "logSession",
        "toggleCmdInput", "toggleQuickCmdBar",
        "toggleLeftSidebar", "toggleRightSidebar",
        "zoomIn", "zoomOut", "zoomReset", "fullScreen"
    };
    for(const QString &id : kIds) {
        setCustomShortcut(id, QKeySequence::fromString(defaultShortcut(id), QKeySequence::PortableText));
    }
}

bool QWoSetting::matchesKeyEvent(int key, Qt::KeyboardModifiers mods, const QKeySequence &seq)
{
    if(seq.isEmpty()) {
        return false;
    }
    Qt::KeyboardModifiers cleanMods = mods & (Qt::ControlModifier | Qt::ShiftModifier | Qt::AltModifier | Qt::MetaModifier);
    int normKey = key;
    if(normKey == Qt::Key_Backtab) {
        normKey = Qt::Key_Tab;
        cleanMods |= Qt::ShiftModifier;
    }
    int pressed = normKey | static_cast<int>(cleanMods);
    int target = seq[0];
    int targetKey = target & ~static_cast<int>(Qt::KeyboardModifierMask);
    int targetMods = target & static_cast<int>(Qt::KeyboardModifierMask);
    if(targetKey == Qt::Key_Backtab) {
        targetKey = Qt::Key_Tab;
        targetMods |= static_cast<int>(Qt::ShiftModifier);
    }
    return pressed == (targetKey | targetMods);
}
