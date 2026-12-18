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

#include "qwoshowerwidget.h"

#include <QPointer>
#include <QRegularExpression>
#include <QString>
#include <QUrl>

class QLabel;
class QLineEdit;
class QPushButton;
class QStackedWidget;
class QToolButton;
class QWidget;

namespace WoWebBrowserUtil {

inline QString restorableUrl(const QString &raw)
{
    const QUrl url(raw.trimmed());
    const bool isHttp = (url.scheme() == "https" || url.scheme() == "http");
    if(!url.isValid() || (!isHttp && !url.isLocalFile()) || (isHttp && url.host().isEmpty())) {
        return {};
    }
    return url.toString(QUrl::RemoveUserInfo | QUrl::RemoveQuery | QUrl::RemoveFragment | QUrl::FullyEncoded);
}

struct CertificateException {
    QUrl url;
    QByteArray sha256;

    bool sameOrigin(const QUrl &request) const
    {
        return url.isValid() && request.isValid() && !url.host().isEmpty()
            && url.scheme() == "https" && request.scheme() == "https"
            && url.host() == request.host() && url.port(443) == request.port(443);
    }

    bool matches(const QUrl &request, const QByteArray &digest) const
    {
        return sha256.size() == 32 && sha256 == digest && sameOrigin(request);
    }
};

inline bool isIntranetOrIpHost(const QString &host)
{
    const QString h = host.trimmed().toLower();
    if(h.isEmpty()) {
        return false;
    }
    if(h == QLatin1String("localhost") || h == QLatin1String("::1") || h.endsWith(QLatin1String(".local"))
       || h.endsWith(QLatin1String(".lan")) || h.endsWith(QLatin1String(".internal"))) {
        return true;
    }
    // IPv4 literal check
    static const QRegularExpression rxIpv4(QStringLiteral("^\\d{1,3}\\.\\d{1,3}\\.\\d{1,3}\\.\\d{1,3}$"));
    if(rxIpv4.match(h).hasMatch()) {
        return true;
    }
    // Single-label intranet hostname (no dot)
    if(!h.contains(QLatin1Char('.'))) {
        return true;
    }
    return false;
}

inline QString normalizeUrl(const QString &rawInput)
{
    const QString s = rawInput.trimmed();
    if(s.isEmpty()) {
        return QStringLiteral("about:blank");
    }
    if(s.startsWith(QStringLiteral("http://"), Qt::CaseInsensitive)
       || s.startsWith(QStringLiteral("https://"), Qt::CaseInsensitive)
       || s.startsWith(QStringLiteral("file://"), Qt::CaseInsensitive)
       || s.startsWith(QStringLiteral("about:"), Qt::CaseInsensitive)) {
        return s;
    }

    // Extract host and optional port before first '/'
    const int slashIdx = s.indexOf(QLatin1Char('/'));
    const QString authority = (slashIdx >= 0) ? s.left(slashIdx) : s;
    QString host = authority;
    int port = -1;
    const int colonIdx = authority.lastIndexOf(QLatin1Char(':'));
    if(colonIdx > 0 && !authority.startsWith(QLatin1Char('['))) {
        bool ok = false;
        const int parsed = authority.mid(colonIdx + 1).toInt(&ok);
        if(ok && parsed > 0 && parsed <= 65535) {
            host = authority.left(colonIdx);
            port = parsed;
        }
    }

    // Common HTTPS management ports default to https:// even for intranet IPs
    if(port == 443 || port == 8443 || port == 8006 || port == 9443 || port == 6443) {
        return QStringLiteral("https://") + s;
    }
    if(isIntranetOrIpHost(host)) {
        return QStringLiteral("http://") + s;
    }
    return QStringLiteral("https://") + s;
}

} // namespace WoWebBrowserUtil

class QWoWebBrowserWidget : public QWoShowerWidget
{
    Q_OBJECT
public:
    explicit QWoWebBrowserWidget(const QString &target,
                                 const QString &initialUrl,
                                 QWidget *parent = nullptr);
    ~QWoWebBrowserWidget() override;

    void navigate(const QString &url);
    QString currentUrl() const;
    void setOpenedFromPopup(bool fromPopup);

    void stopSession() override;
    void reconnectSession(bool all) override;

signals:
    void tabTitleChanged(QWoShowerWidget *self, const QString &title);
    void pageActivityDetected(QWoShowerWidget *self);
    void webNotificationRequested(QWoShowerWidget *self, const QString &title, const QString &body);
    void openNewTabRequested(const QString &url);
    void closeTabRequested(QWoShowerWidget *self);

protected:
    bool handleTabMouseEvent(QMouseEvent *ev) override;
    void handleTabContextMenu(QMenu *menu) override;
    QMap<QString, QString> collectUnsafeCloseMessage() override;
    bool isRemoteSession() override;

    void showEvent(QShowEvent *ev) override;
    void hideEvent(QHideEvent *ev) override;
    void resizeEvent(QResizeEvent *ev) override;

private slots:
    void onBackClicked();
    void onForwardClicked();
    void onReloadOrStopClicked();
    void onAddressReturnPressed();
    void onIgnoreCertToggled(bool checked);
    void onDevToolsClicked();
    void onOpenExternalClicked();
    void onRetryInitClicked();
    void initWebView();

private:
    void buildUi();
    void showErrorPanel(const QString &title, const QString &detail);
    void showWebHost();
    void syncNativeBounds();
    void syncNativeVisibility(bool visible);
    void updateNavButtons();

private:
    struct WebView2State;
    WebView2State *m_wv;

    QString m_currentUrl;
    QString m_pendingUrl;
    QString m_lastDocumentTitle;
    WoWebBrowserUtil::CertificateException m_failedCert;
    WoWebBrowserUtil::CertificateException m_allowedCert;
    bool m_isLoading;
    bool m_initStarted;
    bool m_ready;
    bool m_initialLoadDone = false;
    bool m_openedFromPopup = false;
    bool m_hasCommittedPage = false;
    bool m_downloadStartedInPopup = false;
    int m_activePopupDownloads = 0;

    QPointer<QToolButton> m_btnBack;
    QPointer<QToolButton> m_btnForward;
    QPointer<QToolButton> m_btnReload;
    QPointer<QLineEdit> m_editUrl;
    QPointer<QToolButton> m_btnIgnoreCert;
    QPointer<QToolButton> m_btnDevTools;
    QPointer<QToolButton> m_btnExternal;

    QPointer<QStackedWidget> m_stack;
    QPointer<QWidget> m_hostContainer;
    QPointer<QWidget> m_errorPanel;
    QPointer<QLabel> m_lblErrTitle;
    QPointer<QLabel> m_lblErrDetail;
    QPointer<QPushButton> m_btnErrExternal;
    QPointer<QPushButton> m_btnErrRetry;
};
