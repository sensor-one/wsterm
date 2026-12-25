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

#include "qwoversionupgradetipdialog.h"
#include "ui_qwoversionupgradetipdialog.h"
#include "qwomainwindow.h"
#include "qwosetting.h"
#include "qwoutils.h"
#include "version.h"
#include "qkxmessagebox.h"

#include <QCloseEvent>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QInputDialog>
#include <QLineEdit>
#include <QNetworkAccessManager>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QThread>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>
#include <QDebug>

namespace {

static const int kManifestTimeoutMs = 10000;
static const int kDownloadIdleTimeoutMs = 20000;

QString appendCacheBuster(const QString &urlStr)
{
    QUrl url(urlStr);
    QUrlQuery q(url);
    q.removeAllQueryItems(QStringLiteral("_t"));
    q.addQueryItem(QStringLiteral("_t"), QString::number(QDateTime::currentSecsSinceEpoch()));
    url.setQuery(q);
    return url.toString();
}

QString computeFileSha256Hex(const QString &filePath, QString *errOut)
{
    QFile f(filePath);
    if(!f.open(QIODevice::ReadOnly)) {
        if(errOut) {
            *errOut = f.errorString();
        }
        return QString();
    }
    QCryptographicHash hash(QCryptographicHash::Sha256);
    QByteArray buf;
    buf.resize(256 * 1024);
    while(!f.atEnd()) {
        const qint64 n = f.read(buf.data(), buf.size());
        if(n < 0) {
            if(errOut) {
                *errOut = f.errorString();
            }
            return QString();
        }
        if(n > 0) {
            hash.addData(buf.constData(), static_cast<int>(n));
        }
    }
    return QString::fromLatin1(hash.result().toHex()).toLower();
}

#ifdef Q_OS_WIN
QString escapeBatchValue(const QString &s)
{
    QString out = s;
    out.replace(QLatin1Char('%'), QStringLiteral("%%"));
    return out;
}
#endif

class UpdatePrepareThread : public QThread
{
public:
    UpdatePrepareThread(QWoVersionUpgradeTipDialog *dialog,
                        const QString &zipPath,
                        const QString &expectedSha256,
                        const QString &statusVerifyText,
                        const QString &statusExtractText)
        : QThread(nullptr)
        , m_dialog(dialog)
        , m_zipPath(zipPath)
        , m_expectedSha256(expectedSha256)
        , m_statusVerifyText(statusVerifyText)
        , m_statusExtractText(statusExtractText)
    {
    }

protected:
    void run() override
    {
        if(!m_expectedSha256.isEmpty()) {
            QMetaObject::invokeMethod(m_dialog, "onPrepareStatusChanged", Qt::QueuedConnection,
                                      Q_ARG(QString, m_statusVerifyText));
            QString hashErr;
            const QString actual = computeFileSha256Hex(m_zipPath, &hashErr);
            if(actual.isEmpty() || actual != m_expectedSha256) {
                const QString errMsg = QCoreApplication::translate(
                    "QWoVersionUpgradeTipDialog",
                    "Package integrity check (SHA-256) failed.\nExpected: %1\nActual: %2")
                    .arg(m_expectedSha256, actual.isEmpty() ? hashErr : actual);
                QMetaObject::invokeMethod(m_dialog, "onPrepareFinished", Qt::QueuedConnection,
                                          Q_ARG(bool, false),
                                          Q_ARG(bool, true),
                                          Q_ARG(QString, errMsg),
                                          Q_ARG(QString, QString()));
                return;
            }
        }

#ifndef Q_OS_WIN
        const QString errMsg = QCoreApplication::translate(
            "QWoVersionUpgradeTipDialog",
            "Automatic in-place upgrade is only supported on Windows.");
        QMetaObject::invokeMethod(m_dialog, "onPrepareFinished", Qt::QueuedConnection,
                                  Q_ARG(bool, false),
                                  Q_ARG(bool, false),
                                  Q_ARG(QString, errMsg),
                                  Q_ARG(QString, QString()));
        return;
#else
        QMetaObject::invokeMethod(m_dialog, "onPrepareStatusChanged", Qt::QueuedConnection,
                                  Q_ARG(QString, m_statusExtractText));

        const QFileInfo zipInfo(m_zipPath);
        const QString workDir = zipInfo.absolutePath();
        const QString stageDir = QDir(workDir).filePath(QStringLiteral("staged"));
        QDir(stageDir).removeRecursively();
        if(!QDir().mkpath(stageDir)) {
            const QString errMsg = QCoreApplication::translate(
                "QWoVersionUpgradeTipDialog",
                "Failed to create staging directory.");
            QMetaObject::invokeMethod(m_dialog, "onPrepareFinished", Qt::QueuedConnection,
                                      Q_ARG(bool, false),
                                      Q_ARG(bool, false),
                                      Q_ARG(QString, errMsg),
                                      Q_ARG(QString, QString()));
            return;
        }

        QString tarExe = QStringLiteral("C:/Windows/System32/tar.exe");
        if(!QFileInfo::exists(tarExe)) {
            tarExe = QStringLiteral("tar.exe");
        }

        QProcess extractProc;
        extractProc.start(tarExe, QStringList()
                                      << QStringLiteral("-xf")
                                      << QDir::toNativeSeparators(m_zipPath)
                                      << QStringLiteral("-C")
                                      << QDir::toNativeSeparators(stageDir));
        if(!extractProc.waitForStarted(5000) || !extractProc.waitForFinished(120000)
           || extractProc.exitStatus() != QProcess::NormalExit
           || extractProc.exitCode() != 0) {
            const QString stderrText = QString::fromLocal8Bit(extractProc.readAllStandardError()).trimmed();
            const QString errMsg = QCoreApplication::translate(
                "QWoVersionUpgradeTipDialog",
                "Failed to extract archive with tar.exe: %1")
                .arg(stderrText.isEmpty() ? extractProc.errorString() : stderrText);
            QMetaObject::invokeMethod(m_dialog, "onPrepareFinished", Qt::QueuedConnection,
                                      Q_ARG(bool, false),
                                      Q_ARG(bool, false),
                                      Q_ARG(QString, errMsg),
                                      Q_ARG(QString, QString()));
            return;
        }

        // Support both flat archive root (bin/fosterm.exe) and single top-level folder archive.
        QString payloadRoot = stageDir;
        if(!QFileInfo::exists(QDir(payloadRoot).filePath(QStringLiteral("bin/fosterm.exe")))) {
            const QFileInfoList subDirs = QDir(stageDir).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot);
            if(subDirs.size() == 1
               && QFileInfo::exists(QDir(subDirs.at(0).absoluteFilePath()).filePath(QStringLiteral("bin/fosterm.exe")))) {
                payloadRoot = subDirs.at(0).absoluteFilePath();
            }
        }
        if(!QFileInfo::exists(QDir(payloadRoot).filePath(QStringLiteral("bin/fosterm.exe")))) {
            const QString errMsg = QCoreApplication::translate(
                "QWoVersionUpgradeTipDialog",
                "Archive does not contain bin\\fosterm.exe.");
            QMetaObject::invokeMethod(m_dialog, "onPrepareFinished", Qt::QueuedConnection,
                                      Q_ARG(bool, false),
                                      Q_ARG(bool, false),
                                      Q_ARG(QString, errMsg),
                                      Q_ARG(QString, QString()));
            return;
        }

        QMetaObject::invokeMethod(m_dialog, "onPrepareFinished", Qt::QueuedConnection,
                                  Q_ARG(bool, true),
                                  Q_ARG(bool, false),
                                  Q_ARG(QString, QString()),
                                  Q_ARG(QString, payloadRoot));
#endif
    }

private:
    QWoVersionUpgradeTipDialog *m_dialog;
    QString m_zipPath;
    QString m_expectedSha256;
    QString m_statusVerifyText;
    QString m_statusExtractText;
};

} // namespace

// ============================================================================
// QWoUpdateChecker
// ============================================================================

QWoUpdateChecker::QWoUpdateChecker(QObject *parent)
    : QObject(parent)
    , m_nam(new QNetworkAccessManager(this))
    , m_timeoutTimer(new QTimer(this))
    , m_silent(true)
{
    m_nam->setProxy(QNetworkProxy::NoProxy);
    m_timeoutTimer->setSingleShot(true);
    QObject::connect(m_timeoutTimer, SIGNAL(timeout()), this, SLOT(onTimeout()));
}

QWoUpdateChecker::~QWoUpdateChecker()
{
    abort();
}

void QWoUpdateChecker::abort()
{
    if(m_timeoutTimer) {
        m_timeoutTimer->stop();
    }
    if(m_reply) {
        QNetworkReply *r = m_reply;
        m_reply = nullptr;
        r->disconnect(this);
        r->abort();
        r->deleteLater();
    }
}

void QWoUpdateChecker::startCheck(const QString &feedUrl, bool silent)
{
    abort();
    m_silent = silent;
    m_manifestUrl = QWoUpdatePolicy::resolveManifestUrl(feedUrl);
    if(m_manifestUrl.isEmpty()) {
        emit checkFailed(tr("Invalid update source URL. Please configure a valid HTTP/HTTPS URL."));
        return;
    }

    QNetworkRequest req(QUrl(appendCacheBuster(m_manifestUrl)));
    req.setAttribute(QNetworkRequest::FollowRedirectsAttribute, true);
    req.setRawHeader("Cache-Control", "no-cache");
    req.setRawHeader("Pragma", "no-cache");
    req.setHeader(QNetworkRequest::UserAgentHeader,
                  QStringLiteral("FOSTerm/%1").arg(QString::fromLatin1(WOTERM_VERSION)));

    m_reply = m_nam->get(req);
    QObject::connect(m_reply, SIGNAL(finished()), this, SLOT(onFinished()));
    m_timeoutTimer->start(kManifestTimeoutMs);
}

void QWoUpdateChecker::onTimeout()
{
    if(m_reply) {
        QNetworkReply *r = m_reply;
        m_reply = nullptr;
        r->disconnect(this);
        r->abort();
        r->deleteLater();
        emit checkFailed(tr("Connection timed out while checking %1").arg(m_manifestUrl));
    }
}

void QWoUpdateChecker::onFinished()
{
    m_timeoutTimer->stop();
    QNetworkReply *reply = m_reply;
    m_reply = nullptr;
    if(!reply) {
        return;
    }

    const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QNetworkReply::NetworkError netErr = reply->error();
    const QString netErrStr = reply->errorString();
    const QByteArray body = reply->readAll();
    reply->deleteLater();

    if(netErr != QNetworkReply::NoError || httpStatus != 200) {
        if(httpStatus == 404) {
            emit checkFailed(tr("Update manifest not found (HTTP 404): %1").arg(m_manifestUrl));
        } else if(httpStatus > 0) {
            emit checkFailed(tr("Server returned HTTP %1 while checking %2").arg(httpStatus).arg(m_manifestUrl));
        } else {
            emit checkFailed(tr("Network error: %1").arg(netErrStr));
        }
        return;
    }

    const QString currentVer = QWoUpdatePolicy::normalizeVersion(QString::fromLatin1(WOTERM_VERSION));
    QWoUpdatePolicy::UpdateManifest manifest;
    QString parseErr;
    if(!QWoUpdatePolicy::parseManifestJson(body, m_manifestUrl, currentVer, &manifest, &parseErr)) {
        emit checkFailed(tr("Invalid update manifest format: %1").arg(parseErr));
        return;
    }

    if(QWoUpdatePolicy::compareVersions(currentVer, manifest.version) < 0) {
        emit updateAvailable(manifest);
    } else {
        emit alreadyLatest(currentVer, manifest.version);
    }
}

// ============================================================================
// QWoVersionUpgradeTipDialog
// ============================================================================

QWoVersionUpgradeTipDialog::QWoVersionUpgradeTipDialog(const QWoUpdatePolicy::UpdateManifest &manifest,
                                                       QWidget *parent)
    : QDialog(parent)
    , ui(new Ui::QWoVersionUpgradeTipDialog)
    , m_manifest(manifest)
    , m_nam(new QNetworkAccessManager(this))
    , m_downloadFile(nullptr)
    , m_downloadTimer(new QTimer(this))
    , m_downloading(false)
    , m_applyingUpdate(false)
    , m_downloadWriteFailed(false)
    , m_versionSkipped(false)
    , m_recheckRequested(false)
{
    ui->setupUi(this);
    m_nam->setProxy(QNetworkProxy::NoProxy);
    m_downloadTimer->setSingleShot(true);

    setWindowTitle(tr("Version Update"));
    resize(540, 400);

    QObject::connect(ui->btnSkip, SIGNAL(clicked()), this, SLOT(onSkipButtonClicked()));
    QObject::connect(ui->btnBrowser, SIGNAL(clicked()), this, SLOT(onBrowserDownloadClicked()));
    QObject::connect(ui->btnLater, SIGNAL(clicked()), this, SLOT(onLaterButtonClicked()));
    QObject::connect(ui->btnUpgrade, SIGNAL(clicked()), this, SLOT(onUpgradeButtonClicked()));
    QObject::connect(ui->btnSource, SIGNAL(clicked()), this, SLOT(onConfigureSourceClicked()));
    QObject::connect(ui->chkAutoCheck, SIGNAL(toggled(bool)), this, SLOT(onAutoCheckToggled(bool)));
    QObject::connect(m_downloadTimer, SIGNAL(timeout()), this, SLOT(onDownloadTimeout()));

    populateUi();
    setDownloadingState(false);
}

QWoVersionUpgradeTipDialog::~QWoVersionUpgradeTipDialog()
{
    if(m_prepareThread && m_prepareThread->isRunning()) {
        m_prepareThread->wait();
    }
    abortDownload();
    delete ui;
}

void QWoVersionUpgradeTipDialog::check(QWidget *parent, bool isAuto)
{
    Q_UNUSED(parent)
    Q_UNUSED(isAuto)
    // Handled via QWoUpdateChecker + QWoMainWindow so automatic checks stay
    // non-intrusive (Style 2 corner badge).
}

void QWoVersionUpgradeTipDialog::showManifest(const QWoUpdatePolicy::UpdateManifest &manifest,
                                              QWidget *parent,
                                              bool *skippedOut,
                                              bool *recheckRequestedOut)
{
    QWoVersionUpgradeTipDialog dlg(manifest, parent);
    dlg.exec();
    if(skippedOut) {
        *skippedOut = dlg.wasVersionSkipped();
    }
    if(recheckRequestedOut) {
        *recheckRequestedOut = dlg.wasRecheckRequested();
    }
}

bool QWoVersionUpgradeTipDialog::editUpdateSourceDialog(QWidget *parent)
{
    const QString currentEffective = QWoSetting::effectiveUpdateFeedUrl();
    const QString savedCustom = QWoSetting::updateFeedUrl();
    bool ok = false;
    const QString prompt = tr("Enter the intranet update directory or latest.json URL.\n"
                              "Leave empty to restore the default URL (%1):")
                               .arg(QWoUpdatePolicy::defaultFeedUrl());
    const QString input = QInputDialog::getText(
        parent,
        tr("Update Source"),
        prompt,
        QLineEdit::Normal,
        savedCustom.isEmpty() ? currentEffective : savedCustom,
        &ok);
    if(!ok) {
        return false;
    }
    const QString trimmed = input.trimmed();
    if(trimmed.isEmpty()) {
        QWoSetting::setUpdateFeedUrl(QString());
        return true;
    }
    if(QWoUpdatePolicy::resolveManifestUrl(trimmed).isEmpty()) {
        QKxMessageBox::warning(parent,
                               tr("Update Source"),
                               tr("Invalid URL. Please enter a valid HTTP/HTTPS address."));
        return false;
    }
    QWoSetting::setUpdateFeedUrl(trimmed);
    return true;
}

void QWoVersionUpgradeTipDialog::populateUi()
{
    const QString currentVer = QWoUpdatePolicy::normalizeVersion(QString::fromLatin1(WOTERM_VERSION));
    ui->lblVersionSummary->setText(
        tr("New version available: v%1 -> v%2").arg(currentVer, m_manifest.version));

    QFont f = ui->lblVersionSummary->font();
    f.setBold(true);
    ui->lblVersionSummary->setFont(f);

    QStringList meta;
    if(!m_manifest.releaseDate.isEmpty()) {
        meta << m_manifest.releaseDate;
    }
    if(m_manifest.sizeBytes > 0) {
        meta << formatSize(m_manifest.sizeBytes);
    }
    ui->lblReleaseMeta->setText(meta.join(QStringLiteral("  |  ")));

    if(m_manifest.changelogText.isEmpty()) {
        ui->desc->setPlainText(tr("No release notes were provided for this version."));
    } else {
        ui->desc->setPlainText(m_manifest.changelogText);
    }

    ui->chkAutoCheck->blockSignals(true);
    ui->chkAutoCheck->setChecked(QWoSetting::autoCheckUpdateOnStartup());
    ui->chkAutoCheck->blockSignals(false);
}

void QWoVersionUpgradeTipDialog::setDownloadingState(bool downloading)
{
    m_downloading = downloading;
    ui->lblProgressStatus->setVisible(downloading);
    ui->progressBar->setVisible(downloading);
    ui->btnSkip->setEnabled(!downloading);
    ui->btnSource->setEnabled(!downloading);
    ui->btnUpgrade->setEnabled(!downloading);
    ui->btnLater->setText(downloading ? tr("Cancel") : tr("Later"));
    if(!downloading) {
        ui->progressBar->setRange(0, 100);
        ui->progressBar->setValue(0);
        ui->lblProgressStatus->clear();
    }
}

void QWoVersionUpgradeTipDialog::closeEvent(QCloseEvent *ev)
{
    if(m_applyingUpdate) {
        ev->ignore();
        return;
    }
    if(m_downloading) {
        abortDownload();
    }
    QDialog::closeEvent(ev);
}

void QWoVersionUpgradeTipDialog::reject()
{
    if(m_applyingUpdate) {
        return;
    }
    if(m_downloading) {
        abortDownload();
    }
    QDialog::reject();
}

void QWoVersionUpgradeTipDialog::abortDownload()
{
    if(m_downloadTimer) {
        m_downloadTimer->stop();
    }
    if(m_reply) {
        QNetworkReply *r = m_reply;
        m_reply = nullptr;
        r->disconnect(this);
        r->abort();
        r->deleteLater();
    }
    if(m_downloadFile) {
        m_downloadFile->close();
        delete m_downloadFile;
        m_downloadFile = nullptr;
    }
    if(!m_downloadPath.isEmpty()) {
        QFile::remove(m_downloadPath);
        m_downloadPath.clear();
    }
    if(m_downloading) {
        setDownloadingState(false);
    }
}

void QWoVersionUpgradeTipDialog::onSkipButtonClicked()
{
    QWoSetting::setSkipThisVersion(m_manifest.version);
    m_versionSkipped = true;
    accept();
}

void QWoVersionUpgradeTipDialog::onBrowserDownloadClicked()
{
    QDesktopServices::openUrl(QUrl(m_manifest.packageUrl));
}

void QWoVersionUpgradeTipDialog::onLaterButtonClicked()
{
    if(m_downloading) {
        abortDownload();
        return;
    }
    reject();
}

void QWoVersionUpgradeTipDialog::onConfigureSourceClicked()
{
    if(editUpdateSourceDialog(this)) {
        m_recheckRequested = true;
        accept();
    }
}

void QWoVersionUpgradeTipDialog::onAutoCheckToggled(bool checked)
{
    QWoSetting::setAutoCheckUpdateOnStartup(checked);
}

void QWoVersionUpgradeTipDialog::onUpgradeButtonClicked()
{
#ifndef Q_OS_WIN
    QDesktopServices::openUrl(QUrl(m_manifest.packageUrl));
    accept();
    return;
#else
    const QString installRoot = resolveInstallRoot();
    const QString binDir = QDir(installRoot).filePath(QStringLiteral("bin"));
    if(!isDirectoryWritable(installRoot)
       || (QDir(binDir).exists() && !isDirectoryWritable(binDir))) {
        QKxMessageBox::warning(
            this,
            tr("Version Update"),
            tr("The installation directory is not writable:\n%1\n\n"
               "Please use \"Download in Browser\" and extract the update manually.")
                .arg(QDir::toNativeSeparators(installRoot)));
        return;
    }
    startPackageDownload();
#endif
}

bool QWoVersionUpgradeTipDialog::startPackageDownload()
{
    abortDownload();

    const QUrl pkgUrl(m_manifest.packageUrl);
    const QString fileName = QStringLiteral("FOSTerm-v%1-win64-portable.zip").arg(m_manifest.version);

    const QString tempRoot = QDir(QDir::tempPath()).filePath(
        QStringLiteral("FOSTerm-update-%1").arg(m_manifest.version));
    QDir().mkpath(tempRoot);
    m_downloadPath = QDir(tempRoot).filePath(fileName);
    QFile::remove(m_downloadPath);
    m_downloadWriteFailed = false;

    m_downloadFile = new QFile(m_downloadPath, this);
    if(!m_downloadFile->open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        const QString err = m_downloadFile->errorString();
        delete m_downloadFile;
        m_downloadFile = nullptr;
        m_downloadPath.clear();
        QKxMessageBox::warning(this,
                               tr("Version Update"),
                               tr("Failed to create temporary download file: %1").arg(err));
        return false;
    }

    setDownloadingState(true);
    ui->lblProgressStatus->setText(tr("Downloading %1 ...").arg(fileName));

    QNetworkRequest req(pkgUrl);
    req.setAttribute(QNetworkRequest::FollowRedirectsAttribute, true);
    req.setRawHeader("Cache-Control", "no-cache");
    req.setHeader(QNetworkRequest::UserAgentHeader,
                  QStringLiteral("FOSTerm/%1").arg(QString::fromLatin1(WOTERM_VERSION)));

    m_reply = m_nam->get(req);
    QObject::connect(m_reply, SIGNAL(readyRead()), this, SLOT(onDownloadReadyRead()));
    QObject::connect(m_reply, SIGNAL(downloadProgress(qint64,qint64)),
                     this, SLOT(onDownloadProgress(qint64,qint64)));
    QObject::connect(m_reply, SIGNAL(finished()), this, SLOT(onDownloadFinished()));
    m_downloadTimer->start(kDownloadIdleTimeoutMs);
    return true;
}

void QWoVersionUpgradeTipDialog::onDownloadReadyRead()
{
    if(!m_reply || !m_downloadFile) {
        return;
    }
    m_downloadTimer->start(kDownloadIdleTimeoutMs);
    const QByteArray chunk = m_reply->readAll();
    if(!chunk.isEmpty()) {
        if(m_downloadFile->write(chunk) != chunk.size()) {
            m_downloadWriteFailed = true;
            m_reply->abort();
        }
    }
}

void QWoVersionUpgradeTipDialog::onDownloadProgress(qint64 bytesReceived, qint64 bytesTotal)
{
    if(bytesTotal > 0) {
        ui->progressBar->setRange(0, 100);
        const int pct = static_cast<int>((bytesReceived * 100) / bytesTotal);
        ui->progressBar->setValue(qBound(0, pct, 100));
        ui->lblProgressStatus->setText(
            tr("Downloading: %1 / %2 (%3%)")
                .arg(formatSize(bytesReceived), formatSize(bytesTotal))
                .arg(pct));
    } else {
        ui->progressBar->setRange(0, 0);
        ui->lblProgressStatus->setText(tr("Downloading: %1").arg(formatSize(bytesReceived)));
    }
}

void QWoVersionUpgradeTipDialog::onDownloadTimeout()
{
    abortDownload();
    QKxMessageBox::warning(
        this,
        tr("Version Update"),
        tr("Download timed out. Please try again or use \"Download in Browser\"."));
}

void QWoVersionUpgradeTipDialog::onDownloadFinished()
{
    m_downloadTimer->stop();
    QNetworkReply *reply = m_reply;
    m_reply = nullptr;
    if(!reply) {
        return;
    }

    QString diskErr;
    if(m_downloadFile) {
        const QByteArray tail = reply->readAll();
        if(!tail.isEmpty() && !m_downloadWriteFailed) {
            if(m_downloadFile->write(tail) != tail.size()) {
                m_downloadWriteFailed = true;
            }
        }
        if(!m_downloadFile->flush() || m_downloadFile->error() != QFile::NoError) {
            m_downloadWriteFailed = true;
        }
        if(m_downloadWriteFailed) {
            diskErr = m_downloadFile->errorString();
        }
        m_downloadFile->close();
        delete m_downloadFile;
        m_downloadFile = nullptr;
    }

    const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QNetworkReply::NetworkError netErr = reply->error();
    const QString netErrStr = reply->errorString();
    reply->deleteLater();

    const QString savedZip = m_downloadPath;
    if(m_downloadWriteFailed) {
        QFile::remove(savedZip);
        m_downloadPath.clear();
        setDownloadingState(false);
        QKxMessageBox::warning(
            this,
            tr("Version Update"),
            tr("Failed to write downloaded package to disk: %1").arg(diskErr));
        return;
    }
    if(netErr != QNetworkReply::NoError || httpStatus != 200) {
        QFile::remove(savedZip);
        m_downloadPath.clear();
        setDownloadingState(false);
        QKxMessageBox::warning(
            this,
            tr("Version Update"),
            tr("Download failed (HTTP %1): %2").arg(httpStatus).arg(netErrStr));
        return;
    }

    m_applyingUpdate = true;
    m_pendingZipPath = savedZip;
    ui->btnLater->setEnabled(false);
    ui->progressBar->setRange(0, 0);
    ui->lblProgressStatus->setText(
        m_manifest.sha256.isEmpty()
            ? tr("Extracting and verifying package...")
            : tr("Verifying SHA-256 checksum..."));

    UpdatePrepareThread *worker = new UpdatePrepareThread(
        this,
        savedZip,
        m_manifest.sha256,
        tr("Verifying SHA-256 checksum..."),
        tr("Extracting and verifying package..."));
    m_prepareThread = worker;
    QObject::connect(worker, SIGNAL(finished()), worker, SLOT(deleteLater()));
    worker->start();
}

void QWoVersionUpgradeTipDialog::onPrepareStatusChanged(const QString &statusText)
{
    if(ui && ui->lblProgressStatus) {
        ui->lblProgressStatus->setText(statusText);
    }
}

void QWoVersionUpgradeTipDialog::onPrepareFinished(bool ok,
                                                   bool shaFailed,
                                                   const QString &errorMessage,
                                                   const QString &payloadRoot)
{
    const QString savedZip = m_pendingZipPath;
    m_pendingZipPath.clear();

    if(!ok) {
        m_applyingUpdate = false;
        ui->btnLater->setEnabled(true);
        if(shaFailed) {
            QFile::remove(savedZip);
            m_downloadPath.clear();
            setDownloadingState(false);
            QKxMessageBox::warning(this, tr("Version Update"), errorMessage);
            return;
        }
        m_downloadPath.clear();
        setDownloadingState(false);
        const int ret = QKxMessageBox::warning(
            this,
            tr("Version Update"),
            tr("Automatic upgrade could not start:\n%1\n\n"
               "The downloaded package is kept at:\n%2\n\n"
               "Open the download folder now so you can extract it manually?")
                .arg(errorMessage, QDir::toNativeSeparators(savedZip)),
            QMessageBox::Yes | QMessageBox::No);
        if(ret == QMessageBox::Yes) {
            QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(savedZip).absolutePath()));
        }
        return;
    }

    QString launchErr;
    if(!launchWindowsUpdateScript(savedZip, payloadRoot, &launchErr)) {
        m_applyingUpdate = false;
        ui->btnLater->setEnabled(true);
        m_downloadPath.clear();
        setDownloadingState(false);
        const int ret = QKxMessageBox::warning(
            this,
            tr("Version Update"),
            tr("Automatic upgrade could not start:\n%1\n\n"
               "The downloaded package is kept at:\n%2\n\n"
               "Open the download folder now so you can extract it manually?")
                .arg(launchErr, QDir::toNativeSeparators(savedZip)),
            QMessageBox::Yes | QMessageBox::No);
        if(ret == QMessageBox::Yes) {
            QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(savedZip).absolutePath()));
        }
        return;
    }

    // Clear m_downloadPath so destructor does not delete the package needed by the updater script.
    m_downloadPath.clear();
    m_downloading = false;
    m_applyingUpdate = false;
    if(QWoMainWindow *mw = QWoMainWindow::instance()) {
        mw->saveLastState();
    }
    accept();
    QMetaObject::invokeMethod(QCoreApplication::instance(), "quit", Qt::QueuedConnection);
}

bool QWoVersionUpgradeTipDialog::launchWindowsUpdateScript(const QString &zipPath,
                                                           const QString &payloadRoot,
                                                           QString *errOut)
{
#ifndef Q_OS_WIN
    Q_UNUSED(zipPath)
    Q_UNUSED(payloadRoot)
    if(errOut) {
        *errOut = tr("Automatic in-place upgrade is only supported on Windows.");
    }
    return false;
#else
    const QFileInfo zipInfo(zipPath);
    const QString workDir = zipInfo.absolutePath();
    const QString installRoot = resolveInstallRoot();
    const QString targetExe = QDir(installRoot).filePath(QStringLiteral("bin/fosterm.exe"));
    const QString batPath = QDir(workDir).filePath(QStringLiteral("apply_update.bat"));
    const qint64 pid = QCoreApplication::applicationPid();

    QFile batFile(batPath);
    if(!batFile.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        if(errOut) {
            *errOut = tr("Failed to create updater script: %1").arg(batFile.errorString());
        }
        return false;
    }

    const QString srcNative = escapeBatchValue(QDir::toNativeSeparators(payloadRoot));
    const QString dstNative = escapeBatchValue(QDir::toNativeSeparators(installRoot));
    const QString binNative = escapeBatchValue(QDir::toNativeSeparators(QDir(installRoot).filePath(QStringLiteral("bin"))));
    const QString exeNative = escapeBatchValue(QDir::toNativeSeparators(targetExe));
    const QString workNative = escapeBatchValue(QDir::toNativeSeparators(workDir));

    QString script;
    script += QStringLiteral("@echo off\r\n");
    script += QStringLiteral("chcp 65001 >nul\r\n");
    script += QStringLiteral("setlocal\r\n");
    script += QStringLiteral("cd /d \"%TEMP%\" >nul 2>&1\r\n");
    script += QStringLiteral("set \"SRC_DIR=%1\"\r\n").arg(srcNative);
    script += QStringLiteral("set \"DST_DIR=%1\"\r\n").arg(dstNative);
    script += QStringLiteral("set \"BIN_DIR=%1\"\r\n").arg(binNative);
    script += QStringLiteral("set \"EXE_PATH=%1\"\r\n").arg(exeNative);
    script += QStringLiteral("set \"WORK_DIR=%1\"\r\n").arg(workNative);
    script += QStringLiteral("title FOSTerm Updater\r\n");
    script += QStringLiteral("echo Waiting for FOSTerm (PID %1) to exit...\r\n").arg(pid);
    script += QStringLiteral("set /a WAIT_COUNT=0\r\n");
    script += QStringLiteral(":wait_pid\r\n");
    script += QStringLiteral("tasklist /FI \"PID eq %1\" 2>nul | find /I \"%1\" >nul\r\n").arg(pid);
    script += QStringLiteral("if not errorlevel 1 (\r\n");
    script += QStringLiteral("  set /a WAIT_COUNT+=1\r\n");
    script += QStringLiteral("  if %WAIT_COUNT% LSS 25 (\r\n");
    script += QStringLiteral("    ping 127.0.0.1 -n 2 >nul\r\n");
    script += QStringLiteral("    goto wait_pid\r\n");
    script += QStringLiteral("  )\r\n");
    script += QStringLiteral(")\r\n");
    script += QStringLiteral(":check_others\r\n");
    script += QStringLiteral("tasklist /FI \"IMAGENAME eq fosterm.exe\" 2>nul | find /I \"fosterm.exe\" >nul\r\n");
    script += QStringLiteral("if not errorlevel 1 (\r\n");
    script += QStringLiteral("  echo.\r\n");
    script += QStringLiteral("  echo Another FOSTerm window is still running. Please close all FOSTerm windows.\r\n");
    script += QStringLiteral("  pause\r\n");
    script += QStringLiteral("  goto check_others\r\n");
    script += QStringLiteral(")\r\n");
    script += QStringLiteral("echo Applying FOSTerm update...\r\n");
    script += QStringLiteral("robocopy \"%SRC_DIR%\" \"%DST_DIR%\" /E /R:5 /W:1 /NFL /NDL /NJH /NJS >nul\r\n");
    script += QStringLiteral("if errorlevel 8 goto copy_failed\r\n");
    script += QStringLiteral("echo Launching updated FOSTerm...\r\n");
    script += QStringLiteral("start \"\" /D \"%BIN_DIR%\" \"%EXE_PATH%\"\r\n");
    script += QStringLiteral("ping 127.0.0.1 -n 2 >nul\r\n");
    script += QStringLiteral("rmdir /S /Q \"%WORK_DIR%\" >nul 2>&1\r\n");
    script += QStringLiteral("exit /b 0\r\n");
    script += QStringLiteral(":copy_failed\r\n");
    script += QStringLiteral("echo.\r\n");
    script += QStringLiteral("echo Update failed while copying files. Package is preserved at:\r\n");
    script += QStringLiteral("echo \"%WORK_DIR%\"\r\n");
    script += QStringLiteral("pause\r\n");
    script += QStringLiteral("exit /b 1\r\n");

    batFile.write(script.toUtf8());
    batFile.close();

    const bool launched = QProcess::startDetached(
        QStringLiteral("cmd.exe"),
        QStringList() << QStringLiteral("/C") << QStringLiteral("call") << QDir::toNativeSeparators(batPath),
        QDir::tempPath());
    if(!launched) {
        if(errOut) {
            *errOut = tr("Failed to launch updater script (possibly blocked by security software).");
        }
        return false;
    }
    return true;
#endif
}

QString QWoVersionUpgradeTipDialog::resolveInstallRoot()
{
    const QDir appDir(QCoreApplication::applicationDirPath());
    if(appDir.dirName().compare(QStringLiteral("bin"), Qt::CaseInsensitive) == 0) {
        QDir parentDir = appDir;
        if(parentDir.cdUp() && QFileInfo::exists(parentDir.filePath(QStringLiteral("private")))) {
            return parentDir.absolutePath();
        }
    }
    return appDir.absolutePath();
}

bool QWoVersionUpgradeTipDialog::isDirectoryWritable(const QString &dirPath)
{
    const QString probe = QDir(dirPath).filePath(
        QStringLiteral(".fosterm_write_probe_%1.tmp").arg(QCoreApplication::applicationPid()));
    QFile f(probe);
    if(!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return false;
    }
    f.close();
    f.remove();
    return true;
}

QString QWoVersionUpgradeTipDialog::formatSize(qint64 bytes)
{
    if(bytes < 1024) {
        return QStringLiteral("%1 B").arg(bytes);
    }
    if(bytes < 1024 * 1024) {
        return QStringLiteral("%1 KB").arg(QString::number(bytes / 1024.0, 'f', 1));
    }
    return QStringLiteral("%1 MB").arg(QString::number(bytes / (1024.0 * 1024.0), 'f', 1));
}
