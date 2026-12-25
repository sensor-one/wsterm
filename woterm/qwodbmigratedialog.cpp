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

#include "qwodbmigratedialog.h"
#include "ui_qwodbmigratedialog.h"

#include "qkxmessagebox.h"
#include "qwosetting.h"
#include "qwowindtermsessionparser.h"
#include "qwocrtsessionparser.h"


#include <QStringListModel>
#include <QFileDialog>
#include <QSettings>
#include <QDebug>
#include <QTextCodec>
#include <QStandardPaths>
#include <QDir>
#include <QDomDocument>
#include <QPushButton>
#include <QSet>

QWoDBMigrateDialog::QWoDBMigrateDialog(QWidget *parent, int initialSource) :
    QDialog(parent),
    ui(new Ui::QWoDBMigrateDialog)
{
    ui->setupUi(this);

    setWindowTitle(tr("Migrate from other tools"));

    QStringList typs = {
        tr("XShell Sessions directory"),
        tr("SecureCRT sessions directory"),
        tr("SecureCRT XML export file"),
        tr("WindTerm sessions file (user.sessions / *.json)"),
        tr("WindTerm profile or install directory")
    };
    ui->type->setModel(new QStringListModel(typs, ui->type));
    ui->dbPath->setReadOnly(false);
    ui->label_3->setWordWrap(true);

    QString lastPath = QWoSetting::value("sessionImport/lastPath").toString();
    ui->dbPath->setText(lastPath);

    int lastSource = (initialSource >= SourceXShellDir && initialSource <= SourceWindTermDir)
        ? initialSource
        : qBound(0, QWoSetting::value("sessionImport/lastSource", 0).toInt(), typs.size() - 1);
    ui->type->setCurrentIndex(lastSource);
    updateSourceHint(lastSource);

    QObject::connect(ui->btnClose, SIGNAL(clicked()), this, SLOT(close()));
    QObject::connect(ui->btnBrowser, SIGNAL(clicked()), this, SLOT(onBrowserButtonClicked()));
    QObject::connect(ui->btnImport, SIGNAL(clicked()), this, SLOT(onImportSessionButtonClicked()));
    QObject::connect(ui->btnSearch, SIGNAL(clicked()), this, SLOT(onSearchSessionPathButtonClicked()));
    QObject::connect(ui->type, SIGNAL(currentIndexChanged(int)), this, SLOT(onTypsCurrentIndexChanged(int)));

#ifdef Q_OS_WIN
    ui->btnSearch->setVisible(true);
#else
    ui->btnSearch->setVisible(false);
#endif
    adjustSize();
}

QWoDBMigrateDialog::~QWoDBMigrateDialog()
{
    delete ui;
}

void QWoDBMigrateDialog::updateSourceHint(int idx)
{
    if(idx == SourceWindTermFile || idx == SourceWindTermDir) {
        ui->label_3->setText(
            tr("Imports WindTerm SSH/SFTP/Telnet/RLogin/RDP/VNC/Serial sessions, groups, encoding, notes, and jump hosts "
               "(usually located at profiles/default.v10/terminal/user.sessions). WindTerm encrypted passwords are not imported."));
        ui->dbPath->setPlaceholderText(idx == SourceWindTermFile
            ? tr("Select WindTerm user.sessions or .json file...")
            : tr("Select WindTerm install or profiles directory..."));
    }else if(idx == SourceSecureCRTDir || idx == SourceSecureCRTXml) {
        ui->label_3->setText(
            tr("Imports SecureCRT SSH/SSH2 (including custom ports), Telnet, RLogin, RDP, and Serial sessions, preserving nested folder groups, character encoding, and descriptions. Encrypted passwords are not imported."));
        ui->dbPath->setPlaceholderText(idx == SourceSecureCRTXml
            ? tr("Select SecureCRT exported XML file...")
            : tr("Select SecureCRT Sessions directory..."));
    }else{
        ui->label_3->setText(tr("Import only session name, server address, server port and login name."));
        ui->dbPath->setPlaceholderText(QString());
    }
}

void QWoDBMigrateDialog::onBrowserButtonClicked()
{
    QString path;
    QString startDir = ui->dbPath->text().trimmed();
    if(!startDir.isEmpty()) {
        QFileInfo sfi(startDir);
        startDir = sfi.isFile() ? sfi.absolutePath() : (sfi.exists() ? sfi.absoluteFilePath() : QDir::homePath());
    }else{
        startDir = QDir::homePath();
    }

    int idx = ui->type->currentIndex();
    if(idx == SourceXShellDir) {
        // xshell
        path = QFileDialog::getExistingDirectory(this, tr("Xshell session path"), startDir);
    }else if(idx == SourceSecureCRTDir) {
        // SecureCRT
        path = QFileDialog::getExistingDirectory(this, tr("SecureCRT session path"), startDir);
    }else if(idx == SourceSecureCRTXml) {
        // SecureCRT file
        path = QFileDialog::getOpenFileName(this, tr("SecureCRT xml backup file"), startDir, "XML files(*.xml)");
    }else if(idx == SourceWindTermFile) {
        path = QFileDialog::getOpenFileName(
            this,
            tr("WindTerm sessions file"),
            startDir,
            tr("WindTerm sessions (user.sessions *.sessions *.json);;All files (*)"));
    }else if(idx == SourceWindTermDir) {
        path = QFileDialog::getExistingDirectory(this, tr("WindTerm profile or install directory"), startDir);
    }

    if(path.isEmpty()) {
        return;
    }

    ui->dbPath->setText(path);
    QWoSetting::setValue("sessionImport/lastPath", path);
}

void QWoDBMigrateDialog::onImportSessionButtonClicked()
{
    QString path = ui->dbPath->text().trimmed();
    if(path.isEmpty()) {
        QKxMessageBox::information(this, tr("Session path"), tr("Please specify the file path for session import."));
        return;
    }

    QList<HostInfo> importedList;
    int skippedUnsupported = 0;
    QStringList parseWarnings;

    int idx = ui->type->currentIndex();
    if(idx == SourceXShellDir) {
        QFileInfo fi(path);
        if(!fi.isDir()) {
            QKxMessageBox::information(this, tr("Session path"), tr("Please specify the file path for session import."));
            return;
        }
        QMap<QString, QList<HostInfo>> all;
        handleXShellSessionImport(path, all);
        for(auto it = all.begin(); it != all.end(); ++it) {
            const QList<HostInfo> &his = it.value();
            for(int i = 0; i < his.size(); ++i) {
                importedList.append(his.at(i));
            }
        }
    }else if(idx == SourceSecureCRTDir || idx == SourceSecureCRTXml) {
        QFileInfo fi(path);
        if(idx == SourceSecureCRTDir && !fi.isDir()) {
            QKxMessageBox::information(this, tr("Session path"), tr("Please specify the file path for session import."));
            return;
        }
        if(idx == SourceSecureCRTXml && !fi.isFile()) {
            QKxMessageBox::information(this, tr("Session xml file"), tr("Please specify the xml file for session import."));
            return;
        }
        const SecureCRTSessionParser::ParseResult parsed = (idx == SourceSecureCRTDir)
            ? SecureCRTSessionParser::parseSessionsDirectory(path)
            : SecureCRTSessionParser::parseXmlFile(path);
        importedList = parsed.sessions;
        skippedUnsupported = parsed.skippedLocalOrUnsupported + parsed.skippedInvalid;
        parseWarnings = parsed.warnings;
        if(importedList.isEmpty()) {
            QString detail = tr("No importable SecureCRT sessions were found.");
            if(!parseWarnings.isEmpty()) {
                detail += QStringLiteral("\n\n") + parseWarnings.first();
            }
            QKxMessageBox::warning(this, tr("Import information"), detail);
            return;
        }
    }else if(idx == SourceWindTermFile || idx == SourceWindTermDir) {
        QFileInfo fi(path);
        if(idx == SourceWindTermFile && !fi.isFile()) {
            QKxMessageBox::information(this, tr("WindTerm sessions file"), tr("Please specify a valid WindTerm user.sessions or JSON file."));
            return;
        }
        if(idx == SourceWindTermDir && !fi.isDir()) {
            QKxMessageBox::information(this, tr("WindTerm directory"), tr("Please specify a valid WindTerm profile or installation directory."));
            return;
        }
        const WindTermSessionParser::ParseResult parsed = WindTermSessionParser::parseFromPath(path);
        importedList = parsed.sessions;
        skippedUnsupported = parsed.skippedLocalOrUnsupported + parsed.skippedInvalid;
        parseWarnings = parsed.warnings;
        if(importedList.isEmpty()) {
            QString detail = tr("No importable WindTerm sessions were found.");
            if(!parseWarnings.isEmpty()) {
                detail += QStringLiteral("\n\n") + parseWarnings.first();
            }
            QKxMessageBox::warning(this, tr("Import information"), detail);
            return;
        }
    }

    if(importedList.isEmpty()) {
        QKxMessageBox::information(this, tr("Import information"), tr("Import a total of %1 session records.").arg(0));
        return;
    }

    // Detect session name collisions with existing FOSTerm sessions so we never overwrite silently
    QSet<QString> existingNames;
    const QList<HostInfo> currentHosts = QWoSshConf::instance()->hostList();
    for(int i = 0; i < currentHosts.size(); ++i) {
        existingNames.insert(currentHosts.at(i).name);
    }

    int conflictCount = 0;
    for(int i = 0; i < importedList.size(); ++i) {
        if(existingNames.contains(importedList.at(i).name)) {
            ++conflictCount;
        }
    }

    WindTermSessionParser::ConflictPolicy policy = WindTermSessionParser::ConflictSkip;
    if(conflictCount > 0) {
        QKxMessageBox box(QMessageBox::Question,
                          tr("Duplicate Sessions Found"),
                          tr("%1 of %2 session(s) already exist with the same name. How would you like to proceed?")
                              .arg(conflictCount)
                              .arg(importedList.size()),
                          QMessageBox::NoButton,
                          this);
        QPushButton *btnSkip = box.addButton(tr("Skip Existing"), QMessageBox::AcceptRole);
        QPushButton *btnKeepBoth = box.addButton(tr("Keep Both (Rename)"), QMessageBox::ActionRole);
        QPushButton *btnOverwrite = box.addButton(tr("Overwrite Existing"), QMessageBox::DestructiveRole);
        QPushButton *btnCancel = box.addButton(QMessageBox::Cancel);
        box.setDefaultButton(btnSkip);
        box.exec();
        QAbstractButton *clicked = box.clickedButton();
        if(clicked == nullptr || clicked == btnCancel) {
            return;
        }
        if(clicked == btnKeepBoth) {
            policy = WindTermSessionParser::ConflictKeepBoth;
        }else if(clicked == btnOverwrite) {
            policy = WindTermSessionParser::ConflictOverwrite;
        }else{
            policy = WindTermSessionParser::ConflictSkip;
        }
    }

    int skippedExisting = 0;
    const QList<HostInfo> toSave = WindTermSessionParser::applyConflictPolicy(
        importedList, existingNames, policy, &skippedExisting);

    QSet<QString> ensuredGroups;
    int savedCount = 0;
    int failedCount = 0;
    for(int i = 0; i < toSave.size(); ++i) {
        const HostInfo &hi = toSave.at(i);
        const QString grp = hi.group.isEmpty() ? QStringLiteral("Default") : hi.group;
        if(!ensuredGroups.contains(grp)) {
            QWoSshConf::instance()->updateGroup(grp);
            ensuredGroups.insert(grp);
        }
        if(QWoSshConf::instance()->modifyOrAppend(hi)) {
            ++savedCount;
        }else{
            ++failedCount;
        }
    }

    QWoSetting::setValue("sessionImport/lastPath", path);

    QString summary = tr("Import a total of %1 session records.").arg(savedCount);
    QStringList extras;
    if(skippedExisting > 0) {
        extras.append(tr("Skipped existing: %1").arg(skippedExisting));
    }
    if(skippedUnsupported > 0) {
        extras.append(tr("Skipped local/unsupported entries: %1").arg(skippedUnsupported));
    }
    if(failedCount > 0) {
        extras.append(tr("Failed to save: %1").arg(failedCount));
    }
    if(!extras.isEmpty()) {
        summary += QStringLiteral("\n") + extras.join(QStringLiteral(" | "));
    }
    if(!parseWarnings.isEmpty()) {
        summary += QStringLiteral("\n\n") + parseWarnings.mid(0, 5).join(QLatin1Char('\n'));
    }
    QKxMessageBox::information(this, tr("Import information"), summary);
}

void QWoDBMigrateDialog::onSearchSessionPathButtonClicked()
{
    QString path = QDir::homePath();
    int idx = ui->type->currentIndex();
    if(idx == SourceXShellDir) {
        // xshell
        path += "/Documents/NetSarang Computer";
        QFileInfo fi(path);
        if(!fi.exists()) {
            QKxMessageBox::information(this, tr("Sessions directory"), tr("The session save path for the specified program was not found, but you can specify one."));
            return;
        }
        QDir d(path);
        QFileInfoList lsfi = d.entryInfoList(QDir::Dirs|QDir::NoDotAndDotDot);
        for(auto it = lsfi.begin(); it != lsfi.end(); it++) {
            QFileInfo fi = *it;
            QString path = fi.absoluteFilePath();
            path += "/Xshell/Sessions";
            QFileInfo hit(path);
            if(!hit.exists()) {
                continue;
            }
            ui->dbPath->setText(hit.absoluteFilePath());
        }
    }else if(idx == SourceSecureCRTDir) {
        // SecureCRT
        path += "/AppData/Roaming/VanDyke/Config/Sessions";
        QFileInfo fi(path);
        if(!fi.exists()) {
            QKxMessageBox::information(this, tr("Sessions directory"), tr("The session save path for the specified program was not found, but you can specify one."));
            return;
        }
        ui->dbPath->setText(fi.absoluteFilePath());
    }else if(idx == SourceWindTermFile || idx == SourceWindTermDir) {
        const QStringList found = WindTermSessionParser::findDefaultWindTermSessionFiles();
        if(found.isEmpty()) {
            QKxMessageBox::information(
                this,
                tr("WindTerm sessions"),
                tr("WindTerm user.sessions was not found automatically.\n"
                   "Please click Browse (...) to select your WindTerm profiles/default.v10/terminal/user.sessions file or WindTerm installation folder."));
            return;
        }
        const QString picked = (idx == SourceWindTermFile)
            ? found.first()
            : QFileInfo(found.first()).absolutePath();
        ui->dbPath->setText(picked);
        QWoSetting::setValue("sessionImport/lastPath", picked);
    }else{
        ui->dbPath->setText("");
    }
}

void QWoDBMigrateDialog::onTypsCurrentIndexChanged(int idx)
{
    QWoSetting::setValue("sessionImport/lastSource", idx);
    updateSourceHint(idx);
}

// support SSH/Telnet/Localshell/Serial/FTP/RLOGIN
void QWoDBMigrateDialog::handleXShellSessionImport(const QString &path, QMap<QString, QList<HostInfo>>& all)
{
    QFileInfo fi(path);
    if(!fi.isDir()) {
        return;
    }
    QDir d(path);
    QList<QFileInfo> infos = d.entryInfoList(QDir::Files|QDir::Dirs|QDir::NoDotAndDotDot);
    for(auto it = infos.begin(); it != infos.end(); it++) {
        QFileInfo info = *it;
        QString fileName = info.absoluteFilePath();
        if(info.isDir()) {
            handleXShellSessionImport(fileName, all);
        }else if(fileName.endsWith(".xsh")) {
            QFile f(fileName);
            if(!f.open(QFile::ReadOnly)) {
                continue;
            }
            QByteArray bytesAll = f.readAll();
            QTextCodec *codec = QTextCodec::codecForUtfText(bytesAll);
            QString content = codec->toUnicode(bytesAll);
            QStringList lines = content.split('\n');
            QMap<QString,QString> kvs;
            for(int i = 0; i < lines.length(); i++) {
                QString line = lines.at(i).simplified();
                int pos = line.indexOf('=');
                if(pos < 0) {
                    continue;
                }
                QString key = line.left(pos).simplified();
                QString val = line.mid(pos+1).simplified();
                kvs.insert(key, val);
            }
            QString key = kvs.value("Protocol");
            HostInfo hi;
            hi.name = info.completeBaseName();
            hi.host = kvs.value("Host");
            hi.user = kvs.value("UserName");
            if(key == "SSH") {
                // SSH
                hi.port = kvs.value("Port", "22").toInt();
                hi.type = SshWithSftp;
            }else if(key == "SFTP") {
                hi.port = kvs.value("Port", "22").toInt();
                hi.type = SftpOnly;
            }else if(key == "TELNET") {
                hi.port = kvs.value("Port", "23").toInt();
                hi.type = Telnet;
            }else if(key == "RLOGIN") {
                hi.port = kvs.value("Port", "513").toInt();
                hi.type = RLogin;
            }else {
                continue;
            }
            if(!hi.isValid()) {
                continue;
            }
            QDir group = info.absoluteDir();
            hi.group = group.dirName();
            QList<HostInfo> his = all.take(hi.group);
            his.append(hi);
            all.insert(hi.group, his);
        }
    }
}
