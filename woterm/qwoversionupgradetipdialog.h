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

#ifndef QWOVERSIONUPGRADETIPDIALOG_H
#define QWOVERSIONUPGRADETIPDIALOG_H

#include "qwoupdatepolicy.h"

#include <QDialog>
#include <QPointer>

class QNetworkAccessManager;
class QNetworkReply;
class QFile;
class QTimer;
class QThread;

namespace Ui {
class QWoVersionUpgradeTipDialog;
}

class QWoUpdateChecker : public QObject
{
    Q_OBJECT
public:
    explicit QWoUpdateChecker(QObject *parent = nullptr);
    ~QWoUpdateChecker();

    void startCheck(const QString &feedUrl, bool silent);
    void abort();
    bool isChecking() const { return !m_reply.isNull(); }

signals:
    void updateAvailable(const QWoUpdatePolicy::UpdateManifest &manifest);
    void alreadyLatest(const QString &currentVersion, const QString &remoteVersion);
    void checkFailed(const QString &errorMessage);

private slots:
    void onFinished();
    void onTimeout();

private:
    QNetworkAccessManager *m_nam;
    QPointer<QNetworkReply> m_reply;
    QTimer *m_timeoutTimer;
    QString m_manifestUrl;
    bool m_silent;
};

class QWoVersionUpgradeTipDialog : public QDialog
{
    Q_OBJECT

public:
    explicit QWoVersionUpgradeTipDialog(const QWoUpdatePolicy::UpdateManifest &manifest,
                                        QWidget *parent = nullptr);
    ~QWoVersionUpgradeTipDialog();

    static void check(QWidget *parent, bool isAuto);
    static void showManifest(const QWoUpdatePolicy::UpdateManifest &manifest,
                             QWidget *parent,
                             bool *skippedOut = nullptr,
                             bool *recheckRequestedOut = nullptr);
    static bool editUpdateSourceDialog(QWidget *parent);

    bool wasVersionSkipped() const { return m_versionSkipped; }
    bool wasRecheckRequested() const { return m_recheckRequested; }

protected:
    void closeEvent(QCloseEvent *ev) override;
    void reject() override;

private slots:
    void onSkipButtonClicked();
    void onBrowserDownloadClicked();
    void onLaterButtonClicked();
    void onUpgradeButtonClicked();
    void onConfigureSourceClicked();
    void onAutoCheckToggled(bool checked);
    void onDownloadReadyRead();
    void onDownloadProgress(qint64 bytesReceived, qint64 bytesTotal);
    void onDownloadFinished();
    void onDownloadTimeout();
    void onPrepareStatusChanged(const QString &statusText);
    void onPrepareFinished(bool ok, bool shaFailed, const QString &errorMessage, const QString &payloadRoot);

private:
    void populateUi();
    void setDownloadingState(bool downloading);
    void abortDownload();
    bool startPackageDownload();
    bool launchWindowsUpdateScript(const QString &zipPath, const QString &payloadRoot, QString *errOut);
    static QString resolveInstallRoot();
    static bool isDirectoryWritable(const QString &dirPath);
    static QString formatSize(qint64 bytes);

private:
    Ui::QWoVersionUpgradeTipDialog *ui;
    QWoUpdatePolicy::UpdateManifest m_manifest;
    QNetworkAccessManager *m_nam;
    QPointer<QNetworkReply> m_reply;
    QPointer<QThread> m_prepareThread;
    QFile *m_downloadFile;
    QTimer *m_downloadTimer;
    QString m_downloadPath;
    QString m_pendingZipPath;
    bool m_downloading;
    bool m_applyingUpdate;
    bool m_downloadWriteFailed;
    bool m_versionSkipped;
    bool m_recheckRequested;
};

#endif // QWOVERSIONUPGRADETIPDIALOG_H
