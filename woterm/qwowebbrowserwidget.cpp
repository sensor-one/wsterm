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

#include "qwowebbrowserwidget.h"
#include "qwosetting.h"

#include <QApplication>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QMessageBox>
#include <QSignalBlocker>
#include <QSharedPointer>
#include <QTemporaryDir>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QHideEvent>
#include <QIcon>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLibrary>
#include <QLineEdit>
#include <QList>
#include <QMenu>
#include <QPushButton>
#include <QResizeEvent>
#include <QShowEvent>
#include <QStackedWidget>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QUrlQuery>
#include <QVBoxLayout>
#include <QVector>

#if defined(Q_OS_WIN) && defined(HAVE_WEBVIEW2_SDK)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#include <ObjBase.h>
#include <WebView2.h>
#include <atomic>
#include <functional>
#include <string>

namespace {

template <typename InterfaceT>
class Wv2HandlerBase : public InterfaceT
{
public:
    Wv2HandlerBase() : m_ref(1) {}
    virtual ~Wv2HandlerBase() {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void **ppv) override
    {
        if(!ppv) {
            return E_POINTER;
        }
        if(riid == IID_IUnknown || riid == __uuidof(InterfaceT)) {
            *ppv = static_cast<InterfaceT*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override
    {
        return ++m_ref;
    }

    ULONG STDMETHODCALLTYPE Release() override
    {
        ULONG c = --m_ref;
        if(c == 0) {
            delete this;
        }
        return c;
    }

private:
    std::atomic<ULONG> m_ref;
};

class EnvCompletedHandler : public Wv2HandlerBase<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>
{
public:
    using Fn = std::function<HRESULT(HRESULT, ICoreWebView2Environment*)>;
    explicit EnvCompletedHandler(Fn fn) : m_fn(std::move(fn)) {}
    HRESULT STDMETHODCALLTYPE Invoke(HRESULT res, ICoreWebView2Environment *env) override
    {
        return m_fn ? m_fn(res, env) : S_OK;
    }
private:
    Fn m_fn;
};

class CtrlCompletedHandler : public Wv2HandlerBase<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>
{
public:
    using Fn = std::function<HRESULT(HRESULT, ICoreWebView2Controller*)>;
    explicit CtrlCompletedHandler(Fn fn) : m_fn(std::move(fn)) {}
    HRESULT STDMETHODCALLTYPE Invoke(HRESULT res, ICoreWebView2Controller *ctrl) override
    {
        return m_fn ? m_fn(res, ctrl) : S_OK;
    }
private:
    Fn m_fn;
};

class NavStartingHandler : public Wv2HandlerBase<ICoreWebView2NavigationStartingEventHandler>
{
public:
    using Fn = std::function<HRESULT(ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs*)>;
    explicit NavStartingHandler(Fn fn) : m_fn(std::move(fn)) {}
    HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2 *sender, ICoreWebView2NavigationStartingEventArgs *args) override
    {
        return m_fn ? m_fn(sender, args) : S_OK;
    }
private:
    Fn m_fn;
};

class NavCompletedHandler : public Wv2HandlerBase<ICoreWebView2NavigationCompletedEventHandler>
{
public:
    using Fn = std::function<HRESULT(ICoreWebView2*, ICoreWebView2NavigationCompletedEventArgs*)>;
    explicit NavCompletedHandler(Fn fn) : m_fn(std::move(fn)) {}
    HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2 *sender, ICoreWebView2NavigationCompletedEventArgs *args) override
    {
        return m_fn ? m_fn(sender, args) : S_OK;
    }
private:
    Fn m_fn;
};

class SourceChangedHandler : public Wv2HandlerBase<ICoreWebView2SourceChangedEventHandler>
{
public:
    using Fn = std::function<HRESULT(ICoreWebView2*, ICoreWebView2SourceChangedEventArgs*)>;
    explicit SourceChangedHandler(Fn fn) : m_fn(std::move(fn)) {}
    HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2 *sender, ICoreWebView2SourceChangedEventArgs *args) override
    {
        return m_fn ? m_fn(sender, args) : S_OK;
    }
private:
    Fn m_fn;
};

class TitleChangedHandler : public Wv2HandlerBase<ICoreWebView2DocumentTitleChangedEventHandler>
{
public:
    using Fn = std::function<HRESULT(ICoreWebView2*, IUnknown*)>;
    explicit TitleChangedHandler(Fn fn) : m_fn(std::move(fn)) {}
    HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2 *sender, IUnknown *args) override
    {
        return m_fn ? m_fn(sender, args) : S_OK;
    }
private:
    Fn m_fn;
};

class NewWindowHandler : public Wv2HandlerBase<ICoreWebView2NewWindowRequestedEventHandler>
{
public:
    using Fn = std::function<HRESULT(ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs*)>;
    explicit NewWindowHandler(Fn fn) : m_fn(std::move(fn)) {}
    HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2 *sender, ICoreWebView2NewWindowRequestedEventArgs *args) override
    {
        return m_fn ? m_fn(sender, args) : S_OK;
    }
private:
    Fn m_fn;
};

class WebMessageHandler : public Wv2HandlerBase<ICoreWebView2WebMessageReceivedEventHandler>
{
public:
    using Fn = std::function<HRESULT(ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs*)>;
    explicit WebMessageHandler(Fn fn) : m_fn(std::move(fn)) {}
    HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2 *sender, ICoreWebView2WebMessageReceivedEventArgs *args) override
    {
        return m_fn ? m_fn(sender, args) : S_OK;
    }
private:
    Fn m_fn;
};

class DownloadStartingHandler : public Wv2HandlerBase<ICoreWebView2DownloadStartingEventHandler>
{
public:
    using Fn = std::function<HRESULT(ICoreWebView2*, ICoreWebView2DownloadStartingEventArgs*)>;
    explicit DownloadStartingHandler(Fn fn) : m_fn(std::move(fn)) {}
    HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2 *sender, ICoreWebView2DownloadStartingEventArgs *args) override
    {
        return m_fn ? m_fn(sender, args) : S_OK;
    }
private:
    Fn m_fn;
};

class DownloadStateChangedHandler : public Wv2HandlerBase<ICoreWebView2StateChangedEventHandler>
{
public:
    using Fn = std::function<HRESULT(ICoreWebView2DownloadOperation*, IUnknown*)>;
    explicit DownloadStateChangedHandler(Fn fn) : m_fn(std::move(fn)) {}
    HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2DownloadOperation *sender, IUnknown *args) override
    {
        return m_fn ? m_fn(sender, args) : S_OK;
    }
private:
    Fn m_fn;
};

class CertErrorHandler : public Wv2HandlerBase<ICoreWebView2ServerCertificateErrorDetectedEventHandler>
{
public:
    using Fn = std::function<HRESULT(ICoreWebView2*, ICoreWebView2ServerCertificateErrorDetectedEventArgs*)>;
    explicit CertErrorHandler(Fn fn) : m_fn(std::move(fn)) {}
    HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2 *sender, ICoreWebView2ServerCertificateErrorDetectedEventArgs *args) override
    {
        return m_fn ? m_fn(sender, args) : S_OK;
    }
private:
    Fn m_fn;
};

class ClearCertHandler : public Wv2HandlerBase<ICoreWebView2ClearServerCertificateErrorActionsCompletedHandler>
{
public:
    HRESULT STDMETHODCALLTYPE Invoke(HRESULT) override { return S_OK; }
};

QByteArray certificateDigest(ICoreWebView2ServerCertificateErrorDetectedEventArgs *args)
{
    ICoreWebView2Certificate *cert = nullptr;
    if(FAILED(args->get_ServerCertificate(&cert)) || !cert) {
        return {};
    }
    LPWSTR pem = nullptr;
    const HRESULT hr = cert->ToPemEncoding(&pem);
    cert->Release();
    if(FAILED(hr) || !pem) {
        return {};
    }
    QByteArray bytes = QString::fromWCharArray(pem).toLatin1();
    ::CoTaskMemFree(pem);
    bytes.replace("-----BEGIN CERTIFICATE-----", "");
    bytes.replace("-----END CERTIFICATE-----", "");
    const QByteArray der = QByteArray::fromBase64(bytes);
    return der.isEmpty() ? QByteArray() : QCryptographicHash::hash(der, QCryptographicHash::Sha256);
}

typedef HRESULT (STDAPICALLTYPE *CreateEnvWithOptsFn)(
    PCWSTR browserExecutableFolder,
    PCWSTR userDataFolder,
    ICoreWebView2EnvironmentOptions *environmentOptions,
    ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler *environmentCreatedHandler);

typedef HRESULT (STDAPICALLTYPE *GetAvailableVersionFn)(
    PCWSTR browserExecutableFolder,
    LPWSTR *versionInfo);

struct WebView2LoaderApi {
    QLibrary lib;
    CreateEnvWithOptsFn createEnv = nullptr;
    GetAvailableVersionFn getVersion = nullptr;
    bool loaded = false;

    static WebView2LoaderApi &instance()
    {
        static WebView2LoaderApi api;
        if(!api.loaded) {
            const QString appDirDll = QDir::toNativeSeparators(
                QCoreApplication::applicationDirPath() + QStringLiteral("/WebView2Loader.dll"));
            if(QFileInfo::exists(appDirDll)) {
                api.lib.setFileName(appDirDll);
                api.loaded = api.lib.load();
            }
            if(!api.loaded) {
                api.lib.setFileName(QStringLiteral("WebView2Loader"));
                api.loaded = api.lib.load();
            }
            if(api.loaded) {
                api.createEnv = reinterpret_cast<CreateEnvWithOptsFn>(
                    api.lib.resolve("CreateCoreWebView2EnvironmentWithOptions"));
                api.getVersion = reinterpret_cast<GetAvailableVersionFn>(
                    api.lib.resolve("GetAvailableCoreWebView2BrowserVersionString"));
            }
        }
        return api;
    }
};

struct SharedWebView2Env {
    ICoreWebView2Environment *env = nullptr;
    bool creating = false;
    bool versionChecked = false;
    bool versionOk = false;
    HRESULT lastVersionHr = S_OK;
    bool cleanupRegistered = false;
    QList<std::function<void(HRESULT, ICoreWebView2Environment*)>> waiters;

    static SharedWebView2Env &instance()
    {
        static SharedWebView2Env inst;
        return inst;
    }
};

bool isLikelyDirectDownloadUrl(const QString &rawUrl)
{
    const QString trimmed = rawUrl.trimmed();
    if(trimmed.isEmpty()) {
        return false;
    }
    if(trimmed.startsWith(QLatin1String("blob:"), Qt::CaseInsensitive)
       || trimmed.startsWith(QLatin1String("data:"), Qt::CaseInsensitive)) {
        return true;
    }
    const QUrl parsed(trimmed, QUrl::TolerantMode);
    if(!parsed.isValid()) {
        return false;
    }
    const QUrlQuery query(parsed);
    if(query.hasQueryItem(QStringLiteral("download"))) {
        const QString v = query.queryItemValue(QStringLiteral("download")).trimmed().toLower();
        if(v.isEmpty() || v == QLatin1String("1") || v == QLatin1String("true") || v == QLatin1String("yes")) {
            return true;
        }
    }
    const QString disp = query.queryItemValue(QStringLiteral("response-content-disposition")).toLower();
    if(disp.contains(QLatin1String("attachment"))) {
        return true;
    }
    const QString path = parsed.path().toLower();
    static const char *const kDirectDownloadExts[] = {
        ".zip", ".rar", ".7z", ".tar", ".gz", ".tgz", ".bz2", ".xz",
        ".doc", ".docx", ".xls", ".xlsx", ".ppt", ".pptx",
        ".exe", ".msi", ".dmg", ".pkg", ".deb", ".rpm", ".apk", ".iso", ".bin"
    };
    for(int i = 0; i < static_cast<int>(sizeof(kDirectDownloadExts) / sizeof(kDirectDownloadExts[0])); ++i) {
        if(path.endsWith(QLatin1String(kDirectDownloadExts[i]))) {
            return true;
        }
    }
    return false;
}

} // namespace
#endif // Q_OS_WIN && HAVE_WEBVIEW2_SDK

struct QWoWebBrowserWidget::WebView2State
{
#if defined(Q_OS_WIN) && defined(HAVE_WEBVIEW2_SDK)
    struct TrackedDownload {
        ICoreWebView2DownloadOperation *op = nullptr;
        EventRegistrationToken token = {};
    };

    ICoreWebView2Environment *env = nullptr;
    ICoreWebView2Controller *controller = nullptr;
    ICoreWebView2 *webview = nullptr;
    ICoreWebView2_4 *webview4 = nullptr;
    ICoreWebView2_14 *webview14 = nullptr;
    QSharedPointer<QTemporaryDir> exceptionProfile;
    QVector<TrackedDownload> trackedDownloads;

    EventRegistrationToken tokNavStart = {};
    EventRegistrationToken tokNavDone = {};
    EventRegistrationToken tokSrcChanged = {};
    EventRegistrationToken tokTitleChanged = {};
    EventRegistrationToken tokNewWindow = {};
    EventRegistrationToken tokCertErr = {};
    EventRegistrationToken tokWebMsg = {};
    EventRegistrationToken tokDownloadStarting = {};
    bool hasNavStart = false;
    bool hasNavDone = false;
    bool hasSrcChanged = false;
    bool hasTitleChanged = false;
    bool hasNewWindow = false;
    bool hasCertErr = false;
    bool hasWebMsg = false;
    bool hasDownloadStarting = false;

    void releaseTrackedDownloads()
    {
        for(int i = 0; i < trackedDownloads.size(); ++i) {
            TrackedDownload &td = trackedDownloads[i];
            if(td.op) {
                td.op->remove_StateChanged(td.token);
                td.op->Release();
                td.op = nullptr;
            }
        }
        trackedDownloads.clear();
    }

    void releaseAll()
    {
        releaseTrackedDownloads();
        if(webview4) {
            if(hasDownloadStarting) {
                webview4->remove_DownloadStarting(tokDownloadStarting);
                hasDownloadStarting = false;
            }
            webview4->Release();
            webview4 = nullptr;
        }
        if(webview14) {
            if(exceptionProfile) {
                auto *handler = new ClearCertHandler;
                webview14->ClearServerCertificateErrorActions(handler);
                handler->Release();
            }
            if(hasCertErr) {
                webview14->remove_ServerCertificateErrorDetected(tokCertErr);
                hasCertErr = false;
            }
            webview14->Release();
            webview14 = nullptr;
        }
        if(webview) {
            if(hasNavStart) {
                webview->remove_NavigationStarting(tokNavStart);
                hasNavStart = false;
            }
            if(hasNavDone) {
                webview->remove_NavigationCompleted(tokNavDone);
                hasNavDone = false;
            }
            if(hasSrcChanged) {
                webview->remove_SourceChanged(tokSrcChanged);
                hasSrcChanged = false;
            }
            if(hasTitleChanged) {
                webview->remove_DocumentTitleChanged(tokTitleChanged);
                hasTitleChanged = false;
            }
            if(hasNewWindow) {
                webview->remove_NewWindowRequested(tokNewWindow);
                hasNewWindow = false;
            }
            if(hasWebMsg) {
                webview->remove_WebMessageReceived(tokWebMsg);
                hasWebMsg = false;
            }
            webview->Release();
            webview = nullptr;
        }
        if(controller) {
            controller->Close();
            controller->Release();
            controller = nullptr;
        }
        if(env) {
            env->Release();
            env = nullptr;
        }
        if(exceptionProfile) {
            // Allow the browser process to release its profile files after Close().
            const auto profile = exceptionProfile;
            exceptionProfile.clear();
            QTimer::singleShot(5000, qApp, [profile]() { profile->remove(); });
        }
    }
#else
    void releaseAll() {}
#endif
};

QWoWebBrowserWidget::QWoWebBrowserWidget(const QString &target,
                                         const QString &initialUrl,
                                         QWidget *parent)
    : QWoShowerWidget(target.isEmpty() ? tr("Browser") : target, eWebBrowser, parent)
    , m_wv(new WebView2State())
    , m_isLoading(false)
    , m_initStarted(false)
    , m_ready(false)
{
    setAttribute(Qt::WA_DeleteOnClose);
    m_currentUrl = WoWebBrowserUtil::normalizeUrl(initialUrl);
    m_pendingUrl = m_currentUrl;

    buildUi();

    if(m_editUrl && m_currentUrl != QLatin1String("about:blank")) {
        m_editUrl->setText(m_currentUrl);
    }

    // Lazy-init after widget is shown and has a valid native HWND
    QTimer::singleShot(0, this, SLOT(initWebView()));
}

QWoWebBrowserWidget::~QWoWebBrowserWidget()
{
    if(m_wv) {
        m_wv->releaseAll();
        delete m_wv;
        m_wv = nullptr;
    }
}

void QWoWebBrowserWidget::buildUi()
{
    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    // Top browser navigation toolbar
    QWidget *bar = new QWidget(this);
    bar->setObjectName(QStringLiteral("webBrowserToolbar"));
    QHBoxLayout *hlay = new QHBoxLayout(bar);
    hlay->setContentsMargins(6, 4, 6, 4);
    hlay->setSpacing(4);

    auto makeBtn = [bar](const QString &text, const QString &tip, int w = 28) -> QToolButton* {
        QToolButton *b = new QToolButton(bar);
        b->setObjectName(QStringLiteral("webBrowserToolBtn"));
        b->setText(text);
        b->setToolTip(tip);
        b->setFixedHeight(26);
        if(w > 0) {
            b->setFixedWidth(w);
        }
        b->setCursor(Qt::PointingHandCursor);
        return b;
    };

    m_btnBack = makeBtn(QString::fromUtf8("\xE2\x86\x90"), tr("Back"));
    m_btnForward = makeBtn(QString::fromUtf8("\xE2\x86\x92"), tr("Forward"));
    m_btnReload = makeBtn(QString::fromUtf8("\xE2\x86\xBB"), tr("Reload"));
    m_btnBack->setEnabled(false);
    m_btnForward->setEnabled(false);

    m_editUrl = new QLineEdit(bar);
    m_editUrl->setObjectName(QStringLiteral("webBrowserUrlEdit"));
    m_editUrl->setFixedHeight(26);
    m_editUrl->setPlaceholderText(tr("Enter URL (e.g. https://10.0.0.1:8006 or http://192.168.1.1)"));

    m_btnIgnoreCert = makeBtn(tr("Certificate exception"), tr("Review a failed HTTPS certificate for this tab"), 0);
    m_btnIgnoreCert->setCheckable(true);
    m_btnIgnoreCert->setEnabled(false);

    m_btnDevTools = makeBtn(QStringLiteral("F12"), tr("Open Developer Tools"), 36);
    m_btnExternal = makeBtn(tr("External"), tr("Open current URL in system default browser"), 0);

    hlay->addWidget(m_btnBack);
    hlay->addWidget(m_btnForward);
    hlay->addWidget(m_btnReload);
    hlay->addWidget(m_editUrl, 1);
    hlay->addWidget(m_btnIgnoreCert);
    hlay->addWidget(m_btnDevTools);
    hlay->addWidget(m_btnExternal);
    root->addWidget(bar);

    // Content stack: Page 0 = native WebView2 host, Page 1 = friendly fallback / error card
    m_stack = new QStackedWidget(this);

    m_hostContainer = new QWidget(m_stack);
    m_hostContainer->setAttribute(Qt::WA_NativeWindow, true);
    m_hostContainer->setAttribute(Qt::WA_DontCreateNativeAncestors, true);
    m_stack->addWidget(m_hostContainer);

    m_errorPanel = new QWidget(m_stack);
    QVBoxLayout *errOuter = new QVBoxLayout(m_errorPanel);
    errOuter->addStretch(1);

    QFrame *card = new QFrame(m_errorPanel);
    card->setFrameShape(QFrame::StyledPanel);
    card->setMaximumWidth(540);
    QVBoxLayout *cardLay = new QVBoxLayout(card);
    cardLay->setContentsMargins(24, 20, 24, 20);
    cardLay->setSpacing(12);

    m_lblErrTitle = new QLabel(tr("Built-in Browser Unavailable"), card);
    QFont tf = m_lblErrTitle->font();
    tf.setPointSize(tf.pointSize() + 2);
    tf.setBold(true);
    m_lblErrTitle->setFont(tf);
    m_lblErrTitle->setWordWrap(true);
    cardLay->addWidget(m_lblErrTitle);

    m_lblErrDetail = new QLabel(card);
    m_lblErrDetail->setWordWrap(true);
    m_lblErrDetail->setTextInteractionFlags(Qt::TextSelectableByMouse);
    cardLay->addWidget(m_lblErrDetail);

    QHBoxLayout *errBtns = new QHBoxLayout();
    m_btnErrExternal = new QPushButton(tr("Open in System Browser"), card);
    m_btnErrRetry = new QPushButton(tr("Retry"), card);
    m_btnErrRetry->setAutoDefault(false);
    m_btnErrExternal->setAutoDefault(false);
    errBtns->addWidget(m_btnErrExternal);
    errBtns->addWidget(m_btnErrRetry);
    errBtns->addStretch(1);
    cardLay->addLayout(errBtns);

    QHBoxLayout *centerRow = new QHBoxLayout();
    centerRow->addStretch(1);
    centerRow->addWidget(card);
    centerRow->addStretch(1);
    errOuter->addLayout(centerRow);
    errOuter->addStretch(2);

    m_stack->addWidget(m_errorPanel);
    m_stack->setCurrentWidget(m_hostContainer);
    root->addWidget(m_stack, 1);

    QObject::connect(m_btnBack, SIGNAL(clicked()), this, SLOT(onBackClicked()));
    QObject::connect(m_btnForward, SIGNAL(clicked()), this, SLOT(onForwardClicked()));
    QObject::connect(m_btnReload, SIGNAL(clicked()), this, SLOT(onReloadOrStopClicked()));
    QObject::connect(m_editUrl, SIGNAL(returnPressed()), this, SLOT(onAddressReturnPressed()));
    QObject::connect(m_btnIgnoreCert, SIGNAL(toggled(bool)), this, SLOT(onIgnoreCertToggled(bool)));
    QObject::connect(m_btnDevTools, SIGNAL(clicked()), this, SLOT(onDevToolsClicked()));
    QObject::connect(m_btnExternal, SIGNAL(clicked()), this, SLOT(onOpenExternalClicked()));
    QObject::connect(m_btnErrExternal, SIGNAL(clicked()), this, SLOT(onOpenExternalClicked()));
    QObject::connect(m_btnErrRetry, SIGNAL(clicked()), this, SLOT(onRetryInitClicked()));
}

void QWoWebBrowserWidget::showErrorPanel(const QString &title, const QString &detail)
{
    m_btnIgnoreCert->setEnabled(!m_allowedCert.sha256.isEmpty());
    if(m_lblErrTitle) {
        m_lblErrTitle->setText(title);
    }
    if(m_lblErrDetail) {
        m_lblErrDetail->setText(detail);
    }
    if(m_stack && m_errorPanel) {
        m_stack->setCurrentWidget(m_errorPanel);
    }
    syncNativeVisibility(false);
}

void QWoWebBrowserWidget::showWebHost()
{
    if(m_stack && m_hostContainer) {
        m_stack->setCurrentWidget(m_hostContainer);
    }
    syncNativeVisibility(isVisible());
    syncNativeBounds();
}

void QWoWebBrowserWidget::initWebView()
{
    if(m_initStarted) {
        return;
    }
    m_initStarted = true;
    m_initialLoadDone = false;
    m_hasCommittedPage = false;
    m_downloadStartedInPopup = false;
    m_activePopupDownloads = 0;
    m_lastDocumentTitle.clear();

#if defined(Q_OS_WIN) && defined(HAVE_WEBVIEW2_SDK)
    WebView2LoaderApi &api = WebView2LoaderApi::instance();
    if(!api.loaded || api.createEnv == nullptr) {
        m_initStarted = false;
        showErrorPanel(
            tr("WebView2Loader.dll Not Found"),
            tr("The built-in browser requires WebView2Loader.dll in the application bin directory.\n"
               "Other FOSTerm features (SSH, SFTP, RDP, VNC) are unaffected.\n"
               "You can click 'Open in System Browser' to view this URL directly."));
        return;
    }

    // Support offline Fixed Version under bin/webview2/ first, then system Evergreen WebView2 Runtime
    const QString localFixedDir = QDir::toNativeSeparators(
        QCoreApplication::applicationDirPath() + QStringLiteral("/webview2"));
    const bool useFixedDir = QDir(localFixedDir).exists();
    const std::wstring fixedDirW = useFixedDir ? localFixedDir.toStdWString() : std::wstring();
    PCWSTR browserFolder = useFixedDir ? fixedDirW.c_str() : nullptr;

    SharedWebView2Env &shared = SharedWebView2Env::instance();
    if(api.getVersion != nullptr && !shared.versionChecked) {
        LPWSTR verStr = nullptr;
        shared.lastVersionHr = api.getVersion(browserFolder, &verStr);
        if(verStr != nullptr) {
            ::CoTaskMemFree(verStr);
        }
        shared.versionOk = SUCCEEDED(shared.lastVersionHr);
        shared.versionChecked = shared.versionOk;
    }
    if(api.getVersion != nullptr && !shared.versionOk) {
        m_initStarted = false;
        showErrorPanel(
            tr("Microsoft Edge WebView2 Runtime Not Installed"),
            tr("No WebView2 Runtime was detected on this Windows machine (code 0x%1).\n\n"
               "To enable the built-in browser:\n"
               "1. Install Microsoft Edge WebView2 Runtime (Evergreen Standalone Installer x64 for offline intranets), OR\n"
               "2. Extract the WebView2 Fixed Version runtime into FOSTerm's bin/webview2/ folder.\n\n"
               "Meanwhile, you can open this URL directly in your system browser.")
                .arg(static_cast<quint32>(shared.lastVersionHr), 8, 16, QLatin1Char('0')));
        return;
    }

    const bool useIsolatedProfile = !m_allowedCert.sha256.isEmpty();
    QString userDataDir = QDir::toNativeSeparators(
        QDir::cleanPath(QWoSetting::applicationDataPath() + QStringLiteral("/webview2")));
    // ALWAYS_ALLOW is cached by the browser process. Never use it in the shared profile.
    if(useIsolatedProfile) {
        m_wv->exceptionProfile.reset(new QTemporaryDir());
        if(!m_wv->exceptionProfile->isValid()) {
            m_initStarted = false;
            showErrorPanel(tr("Certificate exception"), tr("Cannot create an isolated browser profile."));
            return;
        }
        userDataDir = QDir::toNativeSeparators(m_wv->exceptionProfile->path());
    }

    QPointer<QWoWebBrowserWidget> self(this);
    auto onEnvReady = [self](HRESULT hr, ICoreWebView2Environment *env) {
        if(self.isNull()) {
            return;
        }
        if(FAILED(hr) || env == nullptr) {
            self->m_initStarted = false;
            self->showErrorPanel(
                tr("Failed to Initialize WebView2 Environment"),
                tr("WebView2 environment creation failed (HRESULT 0x%1).\n"
                   "Ensure Microsoft Edge WebView2 Runtime is installed and the data folder is writable.")
                    .arg(static_cast<quint32>(hr), 8, 16, QLatin1Char('0')));
            return;
        }

        if(self->m_wv->env) {
            self->m_wv->env->Release();
        }
        self->m_wv->env = env;
        env->AddRef();

        HWND hwnd = self->m_hostContainer ? reinterpret_cast<HWND>(self->m_hostContainer->winId()) : nullptr;
        if(hwnd == nullptr) {
            self->m_initStarted = false;
            self->showErrorPanel(
                tr("Failed to Create Browser Host Window"),
                tr("Unable to acquire native window handle for WebView2."));
            return;
        }

        auto *ctrlHandler = new CtrlCompletedHandler([self](HRESULT chr, ICoreWebView2Controller *ctrl) -> HRESULT {
            if(self.isNull()) {
                if(ctrl != nullptr) {
                    ctrl->Close();
                }
                return S_OK;
            }
            if(FAILED(chr) || ctrl == nullptr) {
                if(!self->m_wv->exceptionProfile) {
                    SharedWebView2Env &sh = SharedWebView2Env::instance();
                    if(sh.env != nullptr && sh.env == self->m_wv->env) {
                        sh.env->Release();
                        sh.env = nullptr;
                    }
                }
                self->m_initStarted = false;
                self->showErrorPanel(
                    tr("Failed to Create WebView2 Controller"),
                    tr("WebView2 controller creation failed (HRESULT 0x%1).")
                        .arg(static_cast<quint32>(chr), 8, 16, QLatin1Char('0')));
                return S_OK;
            }

            self->m_wv->controller = ctrl;
            ctrl->AddRef();

            ICoreWebView2 *wv = nullptr;
            if(FAILED(ctrl->get_CoreWebView2(&wv)) || wv == nullptr) {
                self->m_initStarted = false;
                self->showErrorPanel(
                    tr("Failed to Acquire WebView2 Instance"),
                    tr("Could not obtain ICoreWebView2 from controller."));
                return S_OK;
            }
            self->m_wv->webview = wv;

            // Optional ICoreWebView2_4 to track popup-triggered file downloads and close blank download tabs
            ICoreWebView2_4 *wv4 = nullptr;
            if(SUCCEEDED(wv->QueryInterface(IID_ICoreWebView2_4, reinterpret_cast<void**>(&wv4))) && wv4 != nullptr) {
                self->m_wv->webview4 = wv4;
                auto *dlHandler = new DownloadStartingHandler([self](ICoreWebView2*, ICoreWebView2DownloadStartingEventArgs *args) -> HRESULT {
                    if(self.isNull() || args == nullptr || !self->m_openedFromPopup || self->m_hasCommittedPage) {
                        return S_OK;
                    }
                    ICoreWebView2DownloadOperation *op = nullptr;
                    if(SUCCEEDED(args->get_DownloadOperation(&op)) && op != nullptr) {
                        self->m_downloadStartedInPopup = true;
                        self->m_activePopupDownloads++;
                        EventRegistrationToken stateTok = {};
                        auto *stateHandler = new DownloadStateChangedHandler([self](ICoreWebView2DownloadOperation *senderOp, IUnknown*) -> HRESULT {
                            if(self.isNull() || senderOp == nullptr) {
                                return S_OK;
                            }
                            COREWEBVIEW2_DOWNLOAD_STATE st = COREWEBVIEW2_DOWNLOAD_STATE_IN_PROGRESS;
                            if(SUCCEEDED(senderOp->get_State(&st))
                               && (st == COREWEBVIEW2_DOWNLOAD_STATE_COMPLETED || st == COREWEBVIEW2_DOWNLOAD_STATE_INTERRUPTED)) {
                                if(self->m_wv) {
                                    for(int i = 0; i < self->m_wv->trackedDownloads.size(); ++i) {
                                        if(self->m_wv->trackedDownloads.at(i).op == senderOp) {
                                            senderOp->remove_StateChanged(self->m_wv->trackedDownloads.at(i).token);
                                            senderOp->Release();
                                            self->m_wv->trackedDownloads.removeAt(i);
                                            break;
                                        }
                                    }
                                }
                                if(self->m_activePopupDownloads > 0) {
                                    self->m_activePopupDownloads--;
                                }
                                if(self->m_activePopupDownloads == 0 && self->m_openedFromPopup && !self->m_hasCommittedPage) {
                                    QTimer::singleShot(300, self.data(), [self]() {
                                        if(self && self->m_openedFromPopup && self->m_downloadStartedInPopup
                                           && self->m_activePopupDownloads == 0 && !self->m_hasCommittedPage
                                           && !self->m_isLoading) {
                                            emit self->closeTabRequested(self.data());
                                        }
                                    });
                                }
                            }
                            return S_OK;
                        });
                        if(SUCCEEDED(op->add_StateChanged(stateHandler, &stateTok))) {
                            WebView2State::TrackedDownload td;
                            td.op = op;
                            td.token = stateTok;
                            self->m_wv->trackedDownloads.append(td);
                        }else{
                            op->Release();
                            if(self->m_activePopupDownloads > 0) {
                                self->m_activePopupDownloads--;
                            }
                        }
                        stateHandler->Release();
                    }
                    return S_OK;
                });
                if(SUCCEEDED(wv4->add_DownloadStarting(dlHandler, &self->m_wv->tokDownloadStarting))) {
                    self->m_wv->hasDownloadStarting = true;
                }
                dlHandler->Release();
            }

            // Optional ICoreWebView2_14 for intranet self-signed certificate override
            ICoreWebView2_14 *wv14 = nullptr;
            if(SUCCEEDED(wv->QueryInterface(IID_ICoreWebView2_14, reinterpret_cast<void**>(&wv14))) && wv14 != nullptr) {
                self->m_wv->webview14 = wv14;
                auto *certHandler = new CertErrorHandler([self](ICoreWebView2*, ICoreWebView2ServerCertificateErrorDetectedEventArgs *args) -> HRESULT {
                    if(!self || !args) {
                        return S_OK;
                    }
                    args->put_Action(COREWEBVIEW2_SERVER_CERTIFICATE_ERROR_ACTION_CANCEL);
                    LPWSTR uri = nullptr;
                    if(FAILED(args->get_RequestUri(&uri)) || !uri) {
                        return S_OK;
                    }
                    const QUrl request(QString::fromWCharArray(uri));
                    ::CoTaskMemFree(uri);
                    const QByteArray digest = certificateDigest(args);
                    if(self->m_wv->exceptionProfile && self->m_allowedCert.matches(request, digest)
                       && self->m_allowedCert.sameOrigin(QUrl(self->m_currentUrl))) {
                        args->put_Action(COREWEBVIEW2_SERVER_CERTIFICATE_ERROR_ACTION_ALWAYS_ALLOW);
                    }else if(!self->m_wv->exceptionProfile && digest.size() == 32
                             && request.matches(QUrl(self->m_currentUrl), QUrl::RemoveFragment)) {
                        // Never offer a certificate from a subresource or a previous navigation.
                        self->m_failedCert.url = request;
                        self->m_failedCert.sha256 = digest;
                        self->m_btnIgnoreCert->setEnabled(true);
                    }
                    return S_OK;
                });
                if(SUCCEEDED(wv14->add_ServerCertificateErrorDetected(certHandler, &self->m_wv->tokCertErr))) {
                    self->m_wv->hasCertErr = true;
                }
                certHandler->Release();
            }

            auto *navStartH = new NavStartingHandler([self](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs *args) -> HRESULT {
                if(!self.isNull()) {
                    if(self->m_downloadStartedInPopup) {
                        self->m_openedFromPopup = false;
                    }
                    self->m_isLoading = true;
                    if(self->m_btnReload) {
                        self->m_btnReload->setText(QString::fromUtf8("\xE2\x9C\x95"));
                        self->m_btnReload->setToolTip(tr("Stop"));
                    }
                    if(args != nullptr) {
                        LPWSTR uri = nullptr;
                        if(SUCCEEDED(args->get_Uri(&uri)) && uri != nullptr) {
                            const QString u = QString::fromWCharArray(uri);
                            ::CoTaskMemFree(uri);
                            if(self->m_wv->exceptionProfile && !self->m_allowedCert.sameOrigin(QUrl(u))) {
                                args->put_Cancel(TRUE);
                                QTimer::singleShot(0, self.data(), [self, u]() {
                                    if(self && self->m_wv->exceptionProfile) {
                                        self->m_currentUrl = u;
                                        self->m_btnIgnoreCert->setChecked(false);
                                    }
                                });
                                return S_OK;
                            }
                            self->m_failedCert = {};
                            self->m_btnIgnoreCert->setEnabled(!self->m_allowedCert.sha256.isEmpty());
                            self->m_currentUrl = u;
                            if(self->m_editUrl && !self->m_editUrl->hasFocus()) {
                                self->m_editUrl->setText(u);
                            }
                        }
                    }
                }
                return S_OK;
            });
            if(SUCCEEDED(wv->add_NavigationStarting(navStartH, &self->m_wv->tokNavStart))) {
                self->m_wv->hasNavStart = true;
            }
            navStartH->Release();

            auto *navDoneH = new NavCompletedHandler([self](ICoreWebView2 *sender, ICoreWebView2NavigationCompletedEventArgs *args) -> HRESULT {
                if(!self.isNull()) {
                    self->m_isLoading = false;
                    self->m_initialLoadDone = true;
                    BOOL isSuccess = FALSE;
                    if(args != nullptr) {
                        args->get_IsSuccess(&isSuccess);
                    }
                    if(isSuccess == TRUE && sender != nullptr) {
                        LPWSTR srcUri = nullptr;
                        if(SUCCEEDED(sender->get_Source(&srcUri)) && srcUri != nullptr) {
                            const QString s = QString::fromWCharArray(srcUri);
                            ::CoTaskMemFree(srcUri);
                            if(!s.isEmpty() && s != QLatin1String("about:blank")) {
                                self->m_hasCommittedPage = true;
                            }
                        }
                    }
                    if(self->m_lastDocumentTitle.isEmpty() && sender != nullptr) {
                        LPWSTR title = nullptr;
                        if(SUCCEEDED(sender->get_DocumentTitle(&title)) && title != nullptr) {
                            self->m_lastDocumentTitle = QString::fromWCharArray(title).trimmed();
                            ::CoTaskMemFree(title);
                        }
                    }
                    if(self->m_btnReload) {
                        self->m_btnReload->setText(QString::fromUtf8("\xE2\x86\xBB"));
                        self->m_btnReload->setToolTip(tr("Reload"));
                    }
                    self->updateNavButtons();
                }
                return S_OK;
            });
            if(SUCCEEDED(wv->add_NavigationCompleted(navDoneH, &self->m_wv->tokNavDone))) {
                self->m_wv->hasNavDone = true;
            }
            navDoneH->Release();

            auto *srcH = new SourceChangedHandler([self](ICoreWebView2 *sender, ICoreWebView2SourceChangedEventArgs*) -> HRESULT {
                if(!self.isNull() && sender != nullptr) {
                    LPWSTR uri = nullptr;
                    if(SUCCEEDED(sender->get_Source(&uri)) && uri != nullptr) {
                        const QString u = QString::fromWCharArray(uri);
                        ::CoTaskMemFree(uri);
                        self->m_currentUrl = u;
                        if(self->m_editUrl && !self->m_editUrl->hasFocus()) {
                            self->m_editUrl->setText(u);
                        }
                    }
                    self->updateNavButtons();
                }
                return S_OK;
            });
            if(SUCCEEDED(wv->add_SourceChanged(srcH, &self->m_wv->tokSrcChanged))) {
                self->m_wv->hasSrcChanged = true;
            }
            srcH->Release();

            auto *titleH = new TitleChangedHandler([self](ICoreWebView2 *sender, IUnknown*) -> HRESULT {
                if(!self.isNull() && sender != nullptr) {
                    LPWSTR title = nullptr;
                    if(SUCCEEDED(sender->get_DocumentTitle(&title)) && title != nullptr) {
                        const QString t = QString::fromWCharArray(title).trimmed();
                        ::CoTaskMemFree(title);
                        if(!t.isEmpty()) {
                            if(self->m_initialLoadDone && !self->m_lastDocumentTitle.isEmpty()
                               && t != self->m_lastDocumentTitle) {
                                emit self->pageActivityDetected(self.data());
                            }
                            self->m_lastDocumentTitle = t;
                            emit self->tabTitleChanged(self.data(), t.left(32));
                        }
                    }
                }
                return S_OK;
            });
            if(SUCCEEDED(wv->add_DocumentTitleChanged(titleH, &self->m_wv->tokTitleChanged))) {
                self->m_wv->hasTitleChanged = true;
            }
            titleH->Release();

            auto *newWinH = new NewWindowHandler([self](ICoreWebView2 *sender, ICoreWebView2NewWindowRequestedEventArgs *args) -> HRESULT {
                if(!self.isNull() && args != nullptr) {
                    LPWSTR uri = nullptr;
                    if(SUCCEEDED(args->get_Uri(&uri)) && uri != nullptr) {
                        const QString u = QString::fromWCharArray(uri);
                        ::CoTaskMemFree(uri);
                        if(!u.isEmpty()) {
                            args->put_Handled(TRUE);
                            const bool canInPlaceDownload =
                                sender != nullptr
                                && isLikelyDirectDownloadUrl(u)
                                && (!self->m_wv->exceptionProfile || self->m_allowedCert.sameOrigin(QUrl(u)));
                            if(canInPlaceDownload) {
                                const std::wstring wurl = u.toStdWString();
                                sender->Navigate(wurl.c_str());
                            }else{
                                emit self->openNewTabRequested(u);
                            }
                        }
                    }
                }
                return S_OK;
            });
            if(SUCCEEDED(wv->add_NewWindowRequested(newWinH, &self->m_wv->tokNewWindow))) {
                self->m_wv->hasNewWindow = true;
            }
            newWinH->Release();

            auto *webMsgH = new WebMessageHandler([self](ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs *args) -> HRESULT {
                if(!self.isNull() && args != nullptr) {
                    LPWSTR rawJson = nullptr;
                    if(SUCCEEDED(args->get_WebMessageAsJson(&rawJson)) && rawJson != nullptr) {
                        const QString jsonStr = QString::fromWCharArray(rawJson);
                        ::CoTaskMemFree(rawJson);
                        const QJsonDocument doc = QJsonDocument::fromJson(jsonStr.toUtf8());
                        if(doc.isObject()) {
                            const QJsonObject obj = doc.object();
                            if(obj.value(QStringLiteral("type")).toString() == QLatin1String("fosterm-notification")) {
                                const QString nTitle = obj.value(QStringLiteral("title")).toString().trimmed().left(120);
                                const QString nBody = obj.value(QStringLiteral("body")).toString().trimmed().left(240);
                                emit self->webNotificationRequested(self.data(), nTitle, nBody);
                            }
                        }
                    }
                }
                return S_OK;
            });
            if(SUCCEEDED(wv->add_WebMessageReceived(webMsgH, &self->m_wv->tokWebMsg))) {
                self->m_wv->hasWebMsg = true;
            }
            webMsgH->Release();

            static const wchar_t kNotifHookScript[] =
                L"(function(){"
                L"if(window.__fostermNotifHooked)return;"
                L"window.__fostermNotifHooked=true;"
                L"function postNotif(title,body){"
                L"try{if(window.chrome&&window.chrome.webview){"
                L"window.chrome.webview.postMessage({type:'fosterm-notification',title:String(title||''),body:String(body||'')});"
                L"}}catch(e){}}"
                L"function FostermNotification(title,options){"
                L"options=options||{};"
                L"this.title=String(title||'');"
                L"this.body=options.body?String(options.body):'';"
                L"this.tag=options.tag?String(options.tag):'';"
                L"this.onclick=null;this.onclose=null;this.onerror=null;this.onshow=null;"
                L"postNotif(this.title,this.body);}"
                L"FostermNotification.permission='granted';"
                L"FostermNotification.requestPermission=function(cb){"
                L"if(typeof cb==='function'){try{cb('granted');}catch(e){}}"
                L"return Promise.resolve('granted');};"
                L"FostermNotification.prototype.close=function(){};"
                L"FostermNotification.prototype.addEventListener=function(){};"
                L"FostermNotification.prototype.removeEventListener=function(){};"
                L"try{window.Notification=FostermNotification;}catch(e){}"
                L"document.addEventListener('click',function(ev){"
                L"try{var el=ev.target;while(el&&el.tagName!=='A'){el=el.parentElement;}"
                L"if(el&&el.hasAttribute('download')&&el.target&&el.target.toLowerCase()==='_blank'){"
                L"el.removeAttribute('target');}}catch(e){}},true);"
                L"})();";
            wv->AddScriptToExecuteOnDocumentCreated(kNotifHookScript, nullptr);

            self->m_ready = true;
            self->m_btnIgnoreCert->setEnabled(!self->m_allowedCert.sha256.isEmpty());
            self->showWebHost();
            self->updateNavButtons();

            if(!self->m_pendingUrl.isEmpty() && self->m_pendingUrl != QLatin1String("about:blank")) {
                const std::wstring wurl = self->m_pendingUrl.toStdWString();
                wv->Navigate(wurl.c_str());
            }
            return S_OK;
        });

        HRESULT ctrlHr = env->CreateCoreWebView2Controller(hwnd, ctrlHandler);
        ctrlHandler->Release();
        if(FAILED(ctrlHr)) {
            if(!self->m_wv->exceptionProfile) {
                SharedWebView2Env &sh = SharedWebView2Env::instance();
                if(sh.env != nullptr && sh.env == self->m_wv->env) {
                    sh.env->Release();
                    sh.env = nullptr;
                }
            }
            self->m_initStarted = false;
            self->showErrorPanel(
                tr("Failed to Create WebView2 Controller"),
                tr("CreateCoreWebView2Controller returned HRESULT 0x%1.")
                    .arg(static_cast<quint32>(ctrlHr), 8, 16, QLatin1Char('0')));
        }
    };

    if(!useIsolatedProfile) {
        if(shared.env != nullptr) {
            onEnvReady(S_OK, shared.env);
            return;
        }
        shared.waiters.append(onEnvReady);
        if(shared.creating) {
            return;
        }
        shared.creating = true;
        QDir().mkpath(userDataDir);
        const std::wstring userDataW = userDataDir.toStdWString();
        auto *envHandler = new EnvCompletedHandler([](HRESULT hr, ICoreWebView2Environment *env) -> HRESULT {
            SharedWebView2Env &s = SharedWebView2Env::instance();
            s.creating = false;
            if(SUCCEEDED(hr) && env != nullptr) {
                if(s.env != nullptr) {
                    s.env->Release();
                }
                s.env = env;
                s.env->AddRef();
                if(!s.cleanupRegistered && qApp != nullptr) {
                    s.cleanupRegistered = true;
                    QObject::connect(qApp, &QCoreApplication::aboutToQuit, []() {
                        SharedWebView2Env &sh = SharedWebView2Env::instance();
                        if(sh.env != nullptr) {
                            sh.env->Release();
                            sh.env = nullptr;
                        }
                    });
                }
            }
            const auto callbacks = s.waiters;
            s.waiters.clear();
            for(int i = 0; i < callbacks.size(); ++i) {
                callbacks.at(i)(hr, env);
            }
            return S_OK;
        });
        HRESULT envHr = api.createEnv(browserFolder, userDataW.c_str(), nullptr, envHandler);
        envHandler->Release();
        if(FAILED(envHr)) {
            shared.creating = false;
            const auto callbacks = shared.waiters;
            shared.waiters.clear();
            for(int i = 0; i < callbacks.size(); ++i) {
                callbacks.at(i)(envHr, nullptr);
            }
        }
        return;
    }

    QDir().mkpath(userDataDir);
    const std::wstring userDataW = userDataDir.toStdWString();
    auto *envHandler = new EnvCompletedHandler([onEnvReady](HRESULT hr, ICoreWebView2Environment *env) -> HRESULT {
        onEnvReady(hr, env);
        return S_OK;
    });
    HRESULT envHr = api.createEnv(browserFolder, userDataW.c_str(), nullptr, envHandler);
    envHandler->Release();
    if(FAILED(envHr)) {
        m_initStarted = false;
        showErrorPanel(
            tr("Failed to Start WebView2"),
            tr("CreateCoreWebView2EnvironmentWithOptions failed (HRESULT 0x%1).")
                .arg(static_cast<quint32>(envHr), 8, 16, QLatin1Char('0')));
    }
#else
    m_initStarted = false;
    showErrorPanel(
        tr("Built-in Browser Is Available on Windows Only"),
        tr("This build does not include the Windows WebView2 browser engine.\n"
           "Click 'Open in System Browser' to view this URL."));
#endif
}

void QWoWebBrowserWidget::navigate(const QString &url)
{
    // Explicit navigation takes ownership even before WebView2 reports NavigationStarting.
    m_openedFromPopup = false;
    const QString norm = WoWebBrowserUtil::normalizeUrl(url);
    m_currentUrl = norm;
    m_pendingUrl = norm;
    m_initialLoadDone = false;
    m_lastDocumentTitle.clear();
    if(m_editUrl) {
        m_editUrl->setText(norm);
    }
#if defined(Q_OS_WIN) && defined(HAVE_WEBVIEW2_SDK)
    if(m_ready && m_wv && m_wv->webview) {
        const std::wstring wurl = norm.toStdWString();
        m_wv->webview->Navigate(wurl.c_str());
    }
#endif
}

QString QWoWebBrowserWidget::currentUrl() const
{
    return m_currentUrl;
}

void QWoWebBrowserWidget::setOpenedFromPopup(bool fromPopup)
{
    m_openedFromPopup = fromPopup;
}

void QWoWebBrowserWidget::stopSession()
{
#if defined(Q_OS_WIN) && defined(HAVE_WEBVIEW2_SDK)
    if(m_ready && m_wv && m_wv->webview) {
        m_wv->webview->Stop();
    }
#endif
}

void QWoWebBrowserWidget::reconnectSession(bool all)
{
    Q_UNUSED(all);
    onReloadOrStopClicked();
}

bool QWoWebBrowserWidget::handleTabMouseEvent(QMouseEvent *ev)
{
    Q_UNUSED(ev);
    return false;
}

void QWoWebBrowserWidget::handleTabContextMenu(QMenu *menu)
{
    if(menu == nullptr) {
        return;
    }
    menu->addAction(tr("Reload"), this, SLOT(onReloadOrStopClicked()));
    menu->addAction(tr("Open in System Browser"), this, SLOT(onOpenExternalClicked()));
    menu->addAction(tr("Open Developer Tools"), this, SLOT(onDevToolsClicked()));
}

QMap<QString, QString> QWoWebBrowserWidget::collectUnsafeCloseMessage()
{
    return QMap<QString, QString>();
}

bool QWoWebBrowserWidget::isRemoteSession()
{
    return false;
}

void QWoWebBrowserWidget::showEvent(QShowEvent *ev)
{
    QWoShowerWidget::showEvent(ev);
    if(m_ready && m_stack && m_stack->currentWidget() == m_hostContainer) {
        syncNativeVisibility(true);
        syncNativeBounds();
    }
}

void QWoWebBrowserWidget::hideEvent(QHideEvent *ev)
{
    syncNativeVisibility(false);
    QWoShowerWidget::hideEvent(ev);
}

void QWoWebBrowserWidget::resizeEvent(QResizeEvent *ev)
{
    QWoShowerWidget::resizeEvent(ev);
    syncNativeBounds();
}

void QWoWebBrowserWidget::syncNativeBounds()
{
#if defined(Q_OS_WIN) && defined(HAVE_WEBVIEW2_SDK)
    if(!m_ready || !m_wv || !m_wv->controller || !m_hostContainer) {
        return;
    }
    const qreal dpr = m_hostContainer->devicePixelRatioF();
    RECT rc;
    rc.left = 0;
    rc.top = 0;
    rc.right = qMax(1, static_cast<int>(m_hostContainer->width() * dpr + 0.5));
    rc.bottom = qMax(1, static_cast<int>(m_hostContainer->height() * dpr + 0.5));
    m_wv->controller->put_Bounds(rc);
#endif
}

void QWoWebBrowserWidget::syncNativeVisibility(bool visible)
{
#if defined(Q_OS_WIN) && defined(HAVE_WEBVIEW2_SDK)
    if(!m_ready || !m_wv || !m_wv->controller) {
        return;
    }
    m_wv->controller->put_IsVisible(visible ? TRUE : FALSE);
#else
    Q_UNUSED(visible);
#endif
}

void QWoWebBrowserWidget::updateNavButtons()
{
#if defined(Q_OS_WIN) && defined(HAVE_WEBVIEW2_SDK)
    if(!m_ready || !m_wv || !m_wv->webview) {
        return;
    }
    BOOL canBack = FALSE;
    BOOL canFwd = FALSE;
    m_wv->webview->get_CanGoBack(&canBack);
    m_wv->webview->get_CanGoForward(&canFwd);
    if(m_btnBack) {
        m_btnBack->setEnabled(canBack == TRUE);
    }
    if(m_btnForward) {
        m_btnForward->setEnabled(canFwd == TRUE);
    }
#endif
}

void QWoWebBrowserWidget::onBackClicked()
{
#if defined(Q_OS_WIN) && defined(HAVE_WEBVIEW2_SDK)
    if(m_ready && m_wv && m_wv->webview) {
        m_wv->webview->GoBack();
    }
#endif
}

void QWoWebBrowserWidget::onForwardClicked()
{
#if defined(Q_OS_WIN) && defined(HAVE_WEBVIEW2_SDK)
    if(m_ready && m_wv && m_wv->webview) {
        m_wv->webview->GoForward();
    }
#endif
}

void QWoWebBrowserWidget::onReloadOrStopClicked()
{
#if defined(Q_OS_WIN) && defined(HAVE_WEBVIEW2_SDK)
    if(m_ready && m_wv && m_wv->webview) {
        if(m_isLoading) {
            m_wv->webview->Stop();
        }else{
            m_wv->webview->Reload();
        }
        return;
    }
#endif
    onRetryInitClicked();
}

void QWoWebBrowserWidget::onAddressReturnPressed()
{
    if(m_editUrl) {
        navigate(m_editUrl->text());
    }
}

void QWoWebBrowserWidget::onIgnoreCertToggled(bool checked)
{
    if(checked) {
        const auto failed = m_failedCert;
        const QString origin = failed.url.toString(QUrl::RemoveUserInfo | QUrl::RemovePath
                                                   | QUrl::RemoveQuery | QUrl::RemoveFragment);
        const QString prompt = tr("The HTTPS certificate for %1 could not be verified.\n\n"
                                  "SHA-256 fingerprint\n%2\n\n"
                                  "Verify this fingerprint with the administrator. Trust this certificate "
                                  "in a temporary browser profile for this tab?")
            .arg(origin, QString::fromLatin1(failed.sha256.toHex(':')));
        if(!failed.matches(failed.url, failed.sha256)
           || QMessageBox::warning(this, tr("Certificate exception"), prompt,
                                   QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes
           || !m_failedCert.matches(failed.url, failed.sha256)) {
            const QSignalBlocker blocker(m_btnIgnoreCert);
            m_btnIgnoreCert->setChecked(false);
            return;
        }
        m_allowedCert = failed;
        m_currentUrl = failed.url.toString();
    }else{
        m_allowedCert = {};
    }
    m_failedCert = {};
    m_btnIgnoreCert->setEnabled(false);
    m_pendingUrl = m_currentUrl;
    onRetryInitClicked();
}

void QWoWebBrowserWidget::onDevToolsClicked()
{
#if defined(Q_OS_WIN) && defined(HAVE_WEBVIEW2_SDK)
    if(m_ready && m_wv && m_wv->webview) {
        m_wv->webview->OpenDevToolsWindow();
    }
#endif
}

void QWoWebBrowserWidget::onOpenExternalClicked()
{
    const QString u = m_editUrl && !m_editUrl->text().trimmed().isEmpty()
        ? WoWebBrowserUtil::normalizeUrl(m_editUrl->text())
        : m_currentUrl;
    if(!u.isEmpty() && u != QLatin1String("about:blank")) {
        QDesktopServices::openUrl(QUrl(u, QUrl::TolerantMode));
    }
}

void QWoWebBrowserWidget::onRetryInitClicked()
{
    if(m_initStarted && !m_ready) {
        return;
    }
    m_isLoading = false;
    if(m_wv) {
        m_wv->releaseAll();
    }
    m_ready = false;
    m_initStarted = false;
    showWebHost();
    initWebView();
}
