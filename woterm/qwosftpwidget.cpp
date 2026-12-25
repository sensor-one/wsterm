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

#include "qwosftpwidget.h"
#include "ui_qwosftpwidget.h"
#include "qwossh.h"
#include "qwosftpremotemodel.h"
#include "qwotermmask.h"
#include "qwopasswordinput.h"
#include "qwosshconf.h"
#include "qkxutils.h"
#include "qwosftptreeview.h"
#include "qwosftpnamedialog.h"
#include "qwosftptransferwidget.h"
#include "qwosetting.h"
#include "qwoloadingwidget.h"
#include "qwoutils.h"
#include "qkxver.h"
#include "qwoshower.h"
#include "qwomainwindow.h"
#include "qwosftpremotemodel.h"
#include "qwosftplocalmodel.h"
#include "qwosftppermissiondialog.h"
#include "qwosftprenamedialog.h"
#include "qkxmessagebox.h"
#include "qkxbuttonassist.h"
#include "qwosftpmovefiledialog.h"
#include "qwosftpeditordialog.h"
#include "qwosessionfileassociationmodel.h"
#include "qwosessionftpproperty.h"
#include "qkxbubblesyncwidget.h"
#include "qkxfilesystemwatcher.h"

#include <QResizeEvent>
#include <QKeyEvent>
#include <QKeySequence>
#include <QSortFilterProxyModel>
#include <QDebug>
#include <QMenu>
#include <QFileDialog>
#include <QDir>
#include <QSplitter>
#include <QBoxLayout>
#include <QInputDialog>
#include <QDesktopServices>
#include <QMimeData>
#include <QDropEvent>
#include <QPushButton>
#include <QToolButton>
#include <QProcess>
#include <QDialog>
#include <QCheckBox>
#include <QGridLayout>
#include <QLabel>
#include <QFrame>
#include <QStyle>
#include <QSet>
#include <QLocale>
#include <QGuiApplication>
#include <QScreen>
#include <QWindow>

#define SYNC_FOLLOW_FLAG    ("syncFollow")

#define MAX_EDIT_FILE_SIZE_SUPPORT          (1024 * 1024 * 5)
#define MAX_EDIT_FILE_SIZE_CONFIRM          (500*1024)
#define TRANSFER_MAX_WIDTH      (560)
#define TRANSFER_MIN_WIDTH      (180)

QWoSftpWidget::QWoSftpWidget(const QString &target, int gid, bool assist, QWidget *parent)
    : QWidget(parent)
    , ui(new Ui::QWoSftpWidget)
    , m_gid(gid)
    , m_isUltimate(true)
    , m_target(target)
    , m_savePassword(false)
    , m_bexit(false)
    , m_bAssist(assist)
    , m_initFailed(false)
    , m_passInputPending(false)
    , m_uploadCheckSeq(0)
{
    setAttribute(Qt::WA_StyledBackground, true);

    ui->setupUi(this);

    cleanupCache();

    m_fileWatcher = new QKxFileSystemWatcher(this);
    QObject::connect(m_fileWatcher, SIGNAL(fileChanged(QString)), this, SLOT(onWatchFileChanged(QString)));

    m_transfer = new QWoSftpTransferWidget(target, gid, m_isUltimate, this);
    m_transfer->installEventFilter(this);
    QObject::connect(m_transfer, SIGNAL(commandStart(int,QVariantMap)), this, SLOT(onTransferCommandStart(int,QVariantMap)));
    QObject::connect(m_transfer, SIGNAL(commandFinish(int,QVariantMap)), this, SLOT(onTransferCommandFinish(int,QVariantMap)));

    m_transfer->hide();
    ui->btnTransfer->setVisible(false);
    if(assist) {
        ui->localArea->deleteLater();
    }else{
        QSplitter *root = new QSplitter(this);
        root->setHandleWidth(3);
        root->setOrientation(Qt::Horizontal);
        root->setContentsMargins(0, 0, 0, 0);

        QBoxLayout *ly = qobject_cast<QBoxLayout*>(layout());
        ly->addWidget(root);
        ly->removeWidget(ui->localArea);
        ly->removeWidget(ui->remoteArea);
        root->addWidget(ui->localArea);
        root->addWidget(ui->remoteArea);

        QVBoxLayout *layout = new QVBoxLayout(ui->localFrame);
        layout->setSpacing(0);
        layout->setMargin(0);
        ui->localFrame->setLayout(layout);
        ui->localFrame->setFrameShape(QFrame::NoFrame);

        m_local = new QWoSftpTreeView(ui->localFrame);
        m_local->setDragDropMode(QAbstractItemView::DropOnly);
        m_local->setAcceptDrops(true);
        m_local->setObjectName("localTreeView");
        m_local->viewport()->installEventFilter(this);
        m_local->viewport()->setObjectName("localViewPort");
        m_local->installEventFilter(this);
        m_local->setSelectionBehavior(QAbstractItemView::SelectRows);
        m_local->setSelectionMode(m_isUltimate ?  QAbstractItemView::MultiSelection : QAbstractItemView::SingleSelection);
        m_local->setIconSize(QSize(20, 20));
        m_local->setSortingEnabled(true);
        m_local->sortByColumn(0, Qt::AscendingOrder);
        layout->addWidget(m_local);
        QWoSftpLocalModel* model = new QWoSftpLocalModel(this);
        m_proxyLocal = new QSortFilterProxyModel(this);
        m_proxyLocal->setSourceModel(model);
        m_proxyLocal->setSortRole(ROLE_MYSORT);
        m_localModel = model;
        m_local->setModel(m_proxyLocal);
        QObject::connect(model, SIGNAL(modelReset()), this, SLOT(onLocalResetModel()), Qt::QueuedConnection);
        m_local->setContextMenuPolicy(Qt::CustomContextMenu);
        QObject::connect(m_local, SIGNAL(doubleClicked(QModelIndex)), this, SLOT(onLocalItemDoubleClicked(QModelIndex)));
        QObject::connect(m_local, SIGNAL(customContextMenuRequested(QPoint)), this, SLOT(onLocalContextMenuRequested(QPoint)));
        QObject::connect(m_localModel, SIGNAL(pathChanged(QString)), this, SLOT(onLocalPathChanged(QString)));
        QObject::connect(m_local, SIGNAL(dropArrived(QList<QUrl>)), this, SLOT(onLocalDropArrived(QList<QUrl>)));

        QObject::connect(ui->btnLocalHome, SIGNAL(clicked()), this, SLOT(onLocalHomeButtonClicked()));
        QObject::connect(ui->btnLocalBack, SIGNAL(clicked()), this, SLOT(onLocalBackButtonClicked()));
        QObject::connect(ui->btnLocalForward, SIGNAL(clicked()), this, SLOT(onLocalForwardButtonClicked()));
        QObject::connect(ui->btnLocalReload, SIGNAL(clicked()), this, SLOT(onLocalReloadButtonClicked()));
        QObject::connect(ui->btnLocalBrowser, SIGNAL(clicked()), this, SLOT(onLocalBrowserButtonClicked()));

        QString pathLast = QWoSetting::value("sftp/lastPathLocal").toString();
        if(pathLast.isEmpty()) {
            model->setHome();
        }else{
            QFileInfo fi(pathLast);
            if(fi.isDir()) {
                model->setPath(pathLast);
            }else{
                model->setHome();
            }
        }
        QKxButtonAssist *my = new QKxButtonAssist("../private/skins/black/keyenter.png", ui->localPath);
        QObject::connect(ui->localPath, SIGNAL(returnPressed()), this, SLOT(onLocalPathReturnPressed()));
        QObject::connect(my, SIGNAL(clicked(int)), this, SLOT(onLocalPathReturnPressed()));
    }

    m_remoteModel = new QWoSftpRemoteModel(this);
    m_proxyRemote = new QSortFilterProxyModel(this);
    m_proxyRemote->setSourceModel(m_remoteModel);
    m_proxyRemote->setSortRole(ROLE_MYSORT);

    QVBoxLayout *layout = new QVBoxLayout(ui->remoteFrame);
    ui->remoteFrame->setLayout(layout);
    ui->remoteFrame->setFrameShape(QFrame::NoFrame);
    layout->setSpacing(0);
    layout->setMargin(0);
    m_remote = new QWoSftpTreeView(ui->remoteFrame);    
    m_remote->setDragDropMode(QAbstractItemView::DropOnly);
    m_remote->setAcceptDrops(true);
    m_remote->viewport()->installEventFilter(this);
    m_remote->installEventFilter(this);
    m_remote->setObjectName("remoteTreeView");
    m_remote->viewport()->setObjectName("remoteViewPort");
    m_remote->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_remote->setSelectionMode(m_isUltimate ? QAbstractItemView::MultiSelection : QAbstractItemView::SingleSelection);
    m_remote->setIconSize(QSize(20, 20));
    m_remote->setSortingEnabled(true);
    m_remote->sortByColumn(0, Qt::AscendingOrder);
    m_remote->setContextMenuPolicy(Qt::CustomContextMenu);
    layout->addWidget(m_remote);
    m_remote->setModel(m_proxyRemote);
    m_loading = new QWoLoadingWidget(QColor(qRgb(18,150,219)), m_remote);

    QObject::connect(m_remote, SIGNAL(doubleClicked(QModelIndex)), this, SLOT(onRemoteItemDoubleClicked(QModelIndex)));
    QObject::connect(m_remote, SIGNAL(customContextMenuRequested(QPoint)), this, SLOT(onRemoteContextMenuRequested(QPoint)));
    QObject::connect(m_remote, SIGNAL(dropArrived(QList<QUrl>)), this, SLOT(onRemoteDropArrived(QList<QUrl>)));
    QObject::connect(ui->btnRemoteHome, SIGNAL(clicked()), this, SLOT(onRemoteHomeButtonClicked()));
    QObject::connect(ui->btnRemoteBack, SIGNAL(clicked()), this, SLOT(onRemoteBackButtonClicked()));
    QObject::connect(ui->btnRemoteForward, SIGNAL(clicked()), this, SLOT(onRemoteForwardButtonClicked()));
    QObject::connect(ui->btnRemoteReload, SIGNAL(clicked()), this, SLOT(onRemoteReloadButtonClicked()));
    QObject::connect(m_remoteModel, SIGNAL(pathChanged(QString)), this, SLOT(onRemotePathChanged(QString)));
    QObject::connect(ui->btnTransfer, SIGNAL(clicked()), this, SLOT(onRemoteTransferButtonClicked()));
    QObject::connect(ui->btnEditors, SIGNAL(clicked()), this, SLOT(onRemoteEditorsButtonClicked()));

    m_btnLocateSsh = new QToolButton(ui->remoteArea);
    m_btnLocateSsh->setObjectName(QStringLiteral("btnRemoteLocateSsh"));
    m_btnLocateSsh->setIcon(QIcon("../private/skins/black/link.png"));
    m_btnLocateSsh->setToolTip(tr("Locate to SSH terminal current directory"));
    int followIdx = ui->horizontalLayout_2->indexOf(ui->btnFollow);
    if(followIdx >= 0) {
        ui->horizontalLayout_2->insertWidget(followIdx, m_btnLocateSsh);
    }else{
        ui->horizontalLayout_2->addWidget(m_btnLocateSsh);
    }
    QObject::connect(m_btnLocateSsh, SIGNAL(clicked()), this, SLOT(onRemoteLocateSshButtonClicked()));

    if(m_isUltimate && assist) {
        ui->btnFollow->setProperty(SYNC_FOLLOW_FLAG, false);
        ui->btnFollow->setIcon(QIcon("../private/skins/black/select2.png"));
        ui->btnFollow->setToolTip(tr("The directory is out of sync with the terminal."));
        QObject::connect(ui->btnFollow, SIGNAL(clicked()), this, SLOT(onRemoteFollowButtonClicked()));
    }else{
        ui->btnFollow->setVisible(false);
    }

    {
        QKxButtonAssist *my = new QKxButtonAssist("../private/skins/black/keyenter.png", ui->remotePath);
        QObject::connect(ui->remotePath, SIGNAL(returnPressed()), this, SLOT(onRemotePathReturnPressed()));
        QObject::connect(my, SIGNAL(clicked(int)), this, SLOT(onRemotePathReturnPressed()));
    }

    QMetaObject::invokeMethod(this, "reconnect", Qt::QueuedConnection);
    QObject::connect(m_remoteModel, SIGNAL(modelReset()), this, SLOT(onRemoteResetModel()), Qt::QueuedConnection);

}

QWoSftpWidget::~QWoSftpWidget()
{
    m_bexit = true;
    m_passInputPending = false;
    if(m_passInput) {
        m_passInput->hide();
        m_passInput->deleteLater();
        m_passInput = nullptr;
    }
    delete ui;

    cleanupEditorsOrFilesWatch();

    release();
}

void QWoSftpWidget::openHome()
{
    QVariantMap dm;
    dm.insert("path", "~");
    sftpGet()->openDir("~", dm);
}

void QWoSftpWidget::openDir(const QStringList &paths)
{
    QVariantMap dm;
    dm.insert("paths", paths);
    sftpGet()->openDir(paths, dm);
}

void QWoSftpWidget::openDir(const QString &path)
{
    QVariantMap dm;
    dm.insert("path", path);
    sftpGet()->openDir(path, dm);
}

void QWoSftpWidget::init(QObject *obj, const QString& type)
{
    if(type == "dialog") {
        QWidget *dlg = qobject_cast<QWidget*>(obj);
        if(dlg) {
            dlg->setParent(this);
        }
    }
}

void QWoSftpWidget::mkDir(const QString &path, int mode)
{
    QVariantMap dm;
    dm.insert("path", path);
    sftpGet()->mkDir(path, mode, dm);
}

void QWoSftpWidget::rmDir(const QString &path)
{
    QVariantMap dm;
    dm.insert("path", path);
    sftpGet()->rmDir(path, dm);
}

void QWoSftpWidget::unlink(const QString &path)
{
    QVariantMap dm;
    dm.insert("path", path);
    sftpGet()->unlink(path, dm);
}

int QWoSftpWidget::textWidth(const QString &txt, const QFont &ft)
{
    QFontMetricsF fm(ft);
    QSizeF sz = fm.size(Qt::TextSingleLine, txt);
    return sz.width();
}

bool QWoSftpWidget::canTransfer()
{
    if(!m_transfer->canAddTask()) {
        showPanelMessage(QMessageBox::Information, tr("Reject request"), tr("Please wait until the current task is completed."));
        return false;
    }
    return true;
}

void QWoSftpWidget::release()
{
    m_pendingUploads.clear();
    m_passInputPending = false;
    if(m_passInput) {
        m_passInput->hide();
    }
    if(m_sftp) {
        m_sftp->abort();
        QWoSshFactory::instance()->release(m_sftp);
    }
    m_sftp = nullptr;
}

QList<QString> QWoSftpWidget::collectUnsafeCloseMessage()
{
    return QList<QString>();
}

void QWoSftpWidget::onTransferAbort()
{
    //
}

void QWoSftpWidget::onConnectionStart()
{
    m_loading->show();
}

void QWoSftpWidget::onConnectionFinished(bool ok)
{
    m_loading->hide();
    if(!ok) {
        onFinishArrived(-1);
    }
}

void QWoSftpWidget::showPasswordInput(const QString &title, const QString &prompt, bool echo)
{
    if(m_bexit) {
        return;
    }
    if(m_passInput == nullptr) {
        QWidget *hostParent = (m_bAssist && window() != nullptr) ? window() : this;
        m_passInput = new QWoPasswordInput(hostParent);
        QObject::connect(m_passInput, SIGNAL(result(QString,bool)), this, SLOT(onPasswordInputResult(QString,bool)));
    }
    if(m_passInputPending && m_passInput->isVisible()) {
        return;
    }
    m_passInputPending = true;
    m_passInput->reset(title, prompt, echo);
    m_passInput->adjustSize();
    // Bind visibility to the owning SFTP panel so background sessions never steal focus
    // or overlap the active session's UI; showEvent() will restore it when returning to this session.
    if(isVisible()) {
        m_passInput->showNormal();
        m_passInput->raise();
        QTimer::singleShot(0, this, SLOT(onAdjustPosition()));
    }else{
        m_passInput->hide();
    }
}

void QWoSftpWidget::showEvent(QShowEvent *ev)
{
    QWidget::showEvent(ev);
    if(m_passInputPending && m_passInput && !m_bexit) {
        m_passInput->showNormal();
        m_passInput->raise();
        QTimer::singleShot(0, this, SLOT(onAdjustPosition()));
    }
}

void QWoSftpWidget::hideEvent(QHideEvent *ev)
{
    QWidget::hideEvent(ev);
    if(m_passInput && m_passInput->isVisible()) {
        m_passInput->hide();
    }
}

void QWoSftpWidget::resizeEvent(QResizeEvent *ev)
{
    QWidget::resizeEvent(ev);
    QSize sz = ev->size();
    //qDebug() << "resizeEvent" << objectName() << sz << ev->oldSize();
    if(m_mask) {
        m_mask->setGeometry(0, 0, sz.width(), sz.height());
    }

    if(m_transfer) {
        int w = transferPreferWidth();
        m_transfer->setFixedWidth(w);
        m_transfer->adjustSize();
        QMetaObject::invokeMethod(this, "resetTransferGeometry", Qt::QueuedConnection);
    }

    if(m_passInput) {
        QTimer::singleShot(0, this, SLOT(onAdjustPosition()));
    }
}

bool QWoSftpWidget::eventFilter(QObject *obj, QEvent *ev)
{
    QEvent::Type t = ev->type();
    //qDebug() << "eventFilter" << t << obj->objectName();
    if(m_local && obj == m_local) {
        if(t == QEvent::KeyPress) {
            QKeyEvent *ke = static_cast<QKeyEvent*>(ev);
            const Qt::KeyboardModifiers mods = ke->modifiers()
                & (Qt::ControlModifier | Qt::ShiftModifier | Qt::AltModifier | Qt::MetaModifier);
            if(mods == Qt::NoModifier) {
                if(ke->key() == Qt::Key_F2) {
                    if(localSelections().size() == 1) {
                        onLocalMenuFileRename();
                    }
                    return true;
                }
                if(ke->key() == Qt::Key_F5) {
                    onLocalMenuReloadDirectory();
                    return true;
                }
                if(ke->key() == Qt::Key_Delete) {
                    if(!localSelections().isEmpty()) {
                        onLocalMenuRemoveSelection();
                    }
                    return true;
                }
                if(ke->key() == Qt::Key_Backspace) {
                    onLocalMenuReturnTopDirectory();
                    return true;
                }
            }
        }
    } else if(m_local && obj == m_local->viewport()) {
        if(t == QEvent::MouseButtonPress) {
            QMouseEvent *me = (QMouseEvent*)ev;
            if(me->button() == Qt::LeftButton) {
                const QModelIndex& idx = m_local->indexAt(me->pos());
                if(!idx.isValid()) {
                    m_local->clearSelection();
                }
            }
        }
    } else if(obj == m_remote) {
        if(t == QEvent::KeyPress) {
            QKeyEvent *ke = static_cast<QKeyEvent*>(ev);
            const Qt::KeyboardModifiers mods = ke->modifiers()
                & (Qt::ControlModifier | Qt::ShiftModifier | Qt::AltModifier | Qt::MetaModifier);
            if(mods == Qt::NoModifier) {
                if(ke->key() == Qt::Key_F2) {
                    if(remoteSelections().size() == 1) {
                        onRemoteMenuRename();
                    }
                    return true;
                }
                if(ke->key() == Qt::Key_F5) {
                    onRemoteMenuReloadDirectory();
                    return true;
                }
                if(ke->key() == Qt::Key_Delete) {
                    if(!remoteSelections().isEmpty()) {
                        onRemoteMenuRemoveSelection();
                    }
                    return true;
                }
                if(ke->key() == Qt::Key_Backspace) {
                    onRemoteMenuReturnTopDirectory();
                    return true;
                }
            }
        } else if(t == QEvent::Resize) {
            QResizeEvent *re = (QResizeEvent*)ev;
            QSize sz = re->size();
            if(m_loading) {
                m_loading->setGeometry(0, 0, sz.width(), sz.height());
            }
        }
    }else if(m_remote && obj == m_remote->viewport()) {
        if(t == QEvent::MouseButtonPress) {
            QMouseEvent *me = (QMouseEvent*)ev;
            if(me->button() == Qt::LeftButton) {
                const QModelIndex& idx = m_remote->indexAt(me->pos());
                if(!idx.isValid()) {
                    m_remote->clearSelection();
                }
            }
        }
    } else if(obj == m_transfer) {
        if(t == QEvent::Resize || t == QEvent::Show) {
            if(m_transfer) {
                resetTransferGeometry();
            }
        }
    }
    return QWidget::eventFilter(obj, ev);
}

void QWoSftpWidget::handleLocalDragEnterEvent(QDropEvent *de)
{
    const QMimeData *md = de->mimeData();
    if(md->hasUrls()) {
        const QList<QUrl>& urls = md->urls();
        for(auto it = urls.begin(); it != urls.end(); it++) {
            const QUrl& url = *it;
            QString localFile = url.toLocalFile();
            if(QFile::exists(localFile)) {
                de->setDropAction(Qt::MoveAction);
                de->setAccepted(true);
                return;
            }
        }
    }else{
        de->ignore();
    }
}

void QWoSftpWidget::handleLocalDropEvent(QDropEvent *de)
{
    const QMimeData *md = de->mimeData();
    if(md->hasUrls()) {
        const QList<QUrl>& urls = md->urls();
        for(auto it = urls.begin(); it != urls.end(); it++) {
            const QUrl& url = *it;
            QString localFile = url.toLocalFile();
            QFileInfo fi(localFile);
            if(fi.exists()) {
                if(fi.isDir()) {
                    m_localModel->setPath(fi.absoluteFilePath());
                }else{
                    m_localModel->setPath(fi.path());
                }
                return;
            }
        }
    }else{
        de->ignore();
    }
}

void QWoSftpWidget::handleRemoteDragEnterEvent(QDropEvent *de)
{
    const QMimeData *md = de->mimeData();
    if(md->hasUrls()) {
        const QList<QUrl>& urls = md->urls();
        for(auto it = urls.begin(); it != urls.end(); it++) {
            const QUrl& url = *it;
            QString localFile = url.toLocalFile();
            if(QFile::exists(localFile)) {
                de->setDropAction(Qt::MoveAction);
                de->setAccepted(true);
                return;
            }
        }
    }else{
        de->ignore();
    }
}

void QWoSftpWidget::handleRemoteDropEvent(QDropEvent *de)
{
    const QMimeData *md = de->mimeData();
    QStringList tasks;
    if(md->hasUrls()) {
        const QList<QFileInfo> infos = SftpUploadPolicy::collectDropFileInfos(md->urls());
        for(const QFileInfo &fi : infos) {
            tasks.append(fi.absoluteFilePath());
        }
    }
    if(!tasks.isEmpty()) {
        QMetaObject::invokeMethod(this, "runUploadTask", Qt::QueuedConnection, Q_ARG(QStringList, tasks));
    }
}

static bool confirmOpenPotentiallyExecutableFile(QWidget *parent, const QString &filePath)
{
    const QString ext = QFileInfo(filePath).suffix().toLower();
    static const QSet<QString> kDangerousExts = {
        QStringLiteral("exe"), QStringLiteral("msi"), QStringLiteral("msp"),
        QStringLiteral("bat"), QStringLiteral("cmd"), QStringLiteral("com"),
        QStringLiteral("ps1"), QStringLiteral("vbs"), QStringLiteral("vbe"),
        QStringLiteral("js"),  QStringLiteral("jse"), QStringLiteral("wsf"),
        QStringLiteral("wsh"), QStringLiteral("scr"), QStringLiteral("pif"),
        QStringLiteral("hta"), QStringLiteral("lnk"), QStringLiteral("reg"),
        QStringLiteral("cpl"), QStringLiteral("dll"), QStringLiteral("jar")
    };
    if(!kDangerousExts.contains(ext)) {
        return true;
    }
    return QKxMessageBox::warning(
        parent,
        QObject::tr("Open file"),
        QObject::tr("The file \"%1\" is an executable or script and may run code on your computer.\n\nDo you really want to open it?")
            .arg(QFileInfo(filePath).fileName()),
        QMessageBox::Yes | QMessageBox::No) == QMessageBox::Yes;
}

void QWoSftpWidget::handleView(const QString &fileSave, const QString &fileRemote)
{
    Q_UNUSED(fileRemote);
    QFileInfo fi(fileSave);
    if(!fi.exists()) {
        QKxMessageBox::information(this, tr("File error"), tr("The temp file has been lost."));
        return;
    }
    if(!confirmOpenPotentiallyExecutableFile(this, fi.absoluteFilePath())) {
        return;
    }
    if(!QDesktopServices::openUrl(QUrl::fromLocalFile(fi.absoluteFilePath()))){
        QKxMessageBox::information(this, tr("Open file"), tr("Failed to open:")+fi.fileName());
    }
}

void QWoSftpWidget::handleEdit(const QString &_fileSave, const QString &fileRemote)
{
    const QString& fileSave = QDir::cleanPath(_fileSave);
    FileAssociation fa;
    if(!QWoSessionFileAssociationModel::instance()->findEditor(fileSave, &fa)) {
        QWoSessionFtpProperty dlg(true, this);
        QObject::connect(&dlg, &QWoSessionFtpProperty::useIt, this, [=,&fa](const QString& appliction, const QString& param){
            fa.application = appliction;
            fa.parameter = param;
        });
        int code = dlg.exec();
        if(code != QDialog::Accepted+1) {
            return;
        }
    }

    QFileInfo fi(fileSave);
    if(!fi.exists()) {
        QKxMessageBox::information(this, tr("File error"), tr("The temp file has been lost."));
        return;
    }

    QFileInfo app(fa.application);
    if(!app.isExecutable()) {
        QKxMessageBox::information(this, tr("Program file error"), tr("The program file has no permission to execute."));
        return;
    }

    FileWatchActive fwa;
    fwa.fileRemote = fileRemote;
    fwa.fileSave = fileSave;
    fwa.lastModified = fi.lastModified();
    m_filesWatch.insert(fileSave, fwa); // Must After QDir::cleanPath(fileSave);
    if(!m_fileWatcher->addPath(fileSave)) {
        qInfo() << "failed to watch file" << fileSave;
    }

    QString fileEdit = QDir::toNativeSeparators(fi.absoluteFilePath());
    QString application = QDir::toNativeSeparators(app.absoluteFilePath());
    QStringList argList;
    QString rawParams = fa.parameter.trimmed();
    if(rawParams.isEmpty()) {
        argList.append(fileEdit);
    }else{
        QString current;
        bool inQuotes = false;
        QChar quoteChar;
        for(int i = 0; i < rawParams.size(); ++i) {
            const QChar ch = rawParams.at(i);
            if(inQuotes) {
                if(ch == quoteChar) {
                    inQuotes = false;
                }else{
                    current.append(ch);
                }
            }else if(ch == QLatin1Char('"') || ch == QLatin1Char('\'')) {
                inQuotes = true;
                quoteChar = ch;
            }else if(ch.isSpace()) {
                if(!current.isEmpty()) {
                    argList.append(current);
                    current.clear();
                }
            }else{
                current.append(ch);
            }
        }
        if(!current.isEmpty()) {
            argList.append(current);
        }
        bool replaced = false;
        for(int i = 0; i < argList.size(); ++i) {
            if(argList.at(i).contains(QStringLiteral("{file}"))) {
                argList[i].replace(QStringLiteral("{file}"), fileEdit);
                replaced = true;
            }
        }
        if(!replaced) {
            argList.append(fileEdit);
        }
    }
    QProcess::startDetached(application, argList);
}

bool QWoSftpWidget::handleEditCommit(const QString &fileSave, const QString &fileRemote, const qint64& dt, bool force)
{
    QFileInfo fi(fileSave);
    if(!fi.exists()) {
        return false;
    }
    QDateTime lastModified = QDateTime::fromMSecsSinceEpoch(dt);
    if(!force && fi.lastModified() == lastModified) {
        return false;
    }
    bool bubbleSync = QWoSetting::value("sftpFileEdit/bubbleSync", true).toBool();
    if(bubbleSync) {
        if(m_sftp) {
            QVariantMap user;
            user.insert("command", "editFile");
            user.insert("local", fileSave);
            user.insert("remote", fileRemote);
            user.insert("bubbleSync", true);
            sftpGet()->upload(fileSave, fileRemote, QWoSshFtp::TP_Override, user);
            QString msg = tr("Ready to submit file: %1").arg(fileRemote);
            bubbleSyncGet()->setMessage(tr("File synchronization"), msg);
        }
    }else if(m_pConfirmSync == nullptr){
        QKxMessageBox dlg(QMessageBox::Information,
                           tr("Modify information"),
                           tr("The content has been modified. Do you need to submit it to the server?"),
                           QMessageBox::Yes|QMessageBox::No,
                           this,
                           Qt::Dialog | Qt::MSWindowsFixedSizeDialogHint | Qt::WindowStaysOnTopHint);
        m_pConfirmSync = &dlg;
        if(dlg.exec() == QMessageBox::Yes && m_sftp) {
            QVariantMap user;
            user.insert("command", "editFile");
            user.insert("local", fileSave);
            user.insert("remote", fileRemote);
            user.insert("bubbleSync", false);
            sftpGet()->upload(fileSave, fileRemote, QWoSshFtp::TP_Override, user);
            return true;
        }
    }
    return false;
}

void QWoSftpWidget::cleanupEditorsOrFilesWatch()
{
    for(auto it = m_filesWatch.begin(); it != m_filesWatch.end(); it++) {
        FileWatchActive act = *it;
        m_fileWatcher->removePath(act.fileSave);
    }
    m_filesWatch.clear();
}

void QWoSftpWidget::reconnect()
{
    if(m_bexit) {
        return;
    }
    m_initFailed = false;
    m_passInputPending = false;
    if(m_passInput) {
        m_passInput->hide();
        m_passInput->deleteLater();
        m_passInput = nullptr;
    }
    release();
    m_transfer->release();

    m_sftp = sftpGet();

    QString path = QWoSetting::value(QString("sftp/lastPathRemote:%1").arg(m_target), "").toString();
    QStringList paths;
    if(!path.isEmpty()) {
        paths.append(path);
    }
    paths.append("~");
    openDir(paths);
    m_loading->show();
}

/**
 * In the loop process, the model is often triggered to reload, resulting in a crash, so this function is added
 */
QList<FileInfo> QWoSftpWidget::remoteSelections()
{
    QItemSelectionModel *model = m_remote->selectionModel();
    QModelIndexList idxs = model->selectedRows();
    QList<FileInfo> lsfi;
    for(int i = 0; i < idxs.length(); i++) {
        QModelIndex idx = idxs.at(i);
        FileInfo fi = idx.data(ROLE_FILEINFO).value<FileInfo>();
        if(fi.name == "." || fi.name == "..") {
            continue;
        }
        lsfi.append(fi);
    }
    return lsfi;
}

QList<QFileInfo> QWoSftpWidget::localSelections()
{
    QItemSelectionModel *model = m_local->selectionModel();
    QModelIndexList idxs = model->selectedRows();
    QList<QFileInfo> lsfi;
    for(int i = 0; i < idxs.length(); i++) {
        QModelIndex idx = idxs.at(i);
        QFileInfo fi = idx.data(ROLE_FILEINFO).value<QFileInfo>();
        if(fi.fileName() == "." || fi.fileName() == "..") {
            continue;
        }
        lsfi.append(fi);
    }
    return lsfi;
}

QHash<QString, SftpRemoteEntry> QWoSftpWidget::buildCachedRemoteEntries(const QList<QFileInfo> &files) const
{
    QHash<QString, SftpRemoteEntry> entries;
    if(m_remoteModel == nullptr) {
        return entries;
    }
    for(const QFileInfo &fi : files) {
        const QString name = fi.fileName();
        if(entries.contains(name)) {
            continue;
        }
        FileInfo rfi;
        if(m_remoteModel->findFile(name, &rfi)) {
            SftpRemoteEntry entry;
            entry.exists = true;
            entry.isDir = rfi.isDir();
            entry.isLink = rfi.isLink();
            entry.size = rfi.size;
            entry.modified = rfi.date;
            entries.insert(name, entry);
        }
    }
    return entries;
}

void QWoSftpWidget::centerDialogInPanel(QDialog *dlg) const
{
    if(dlg == nullptr) {
        return;
    }
    dlg->ensurePolished();
    dlg->adjustSize();
    const QRect anchorGlobal(mapToGlobal(QPoint(0, 0)), size());
    QScreen *scr = QGuiApplication::screenAt(anchorGlobal.center());
    if(!scr && window() && window()->windowHandle()) {
        scr = window()->windowHandle()->screen();
    }
    if(!scr) {
        scr = QGuiApplication::primaryScreen();
    }
    const QRect screenAvail = scr ? scr->availableGeometry() : QRect();
    const QPoint initialPos = SftpUploadPolicy::computeCenteredDialogPos(anchorGlobal, dlg->size(), screenAvail);
    dlg->move(initialPos);
    QPointer<QDialog> guard(dlg);
    QTimer::singleShot(0, dlg, [guard, anchorGlobal, screenAvail]() {
        if(!guard) {
            return;
        }
        const QSize frameSz = guard->frameGeometry().isValid() && !guard->frameGeometry().isEmpty()
            ? guard->frameGeometry().size()
            : guard->size();
        guard->move(SftpUploadPolicy::computeCenteredDialogPos(anchorGlobal, frameSz, screenAvail));
    });
}

int QWoSftpWidget::showPanelMessage(int icon, const QString &title, const QString &text, int buttons)
{
    QKxMessageBox box(static_cast<QMessageBox::Icon>(icon),
                      title,
                      text,
                      static_cast<QMessageBox::StandardButtons>(buttons),
                      this);
    centerDialogInPanel(&box);
    return box.exec();
}

SftpConflictChoice QWoSftpWidget::promptUploadConflict(const QString &remoteDir,
                                                       const SftpUploadCandidate &local,
                                                       const SftpRemoteEntry &remote,
                                                       int remainingConflicts)
{
    return promptTransferConflict(false, remoteDir, local, remote, remainingConflicts);
}

SftpConflictChoice QWoSftpWidget::promptTransferConflict(bool isDownload,
                                                         const QString &targetDir,
                                                         const SftpUploadCandidate &source,
                                                         const SftpRemoteEntry &existing,
                                                         int remainingConflicts)
{
    SftpConflictChoice result;
    result.action = SftpConflictAction::Cancel;
    result.applyToAll = false;

    const bool typeMismatch = (source.isDir != existing.isDir);
    const QString targetPath = isDownload
        ? QDir::cleanPath(targetDir + QStringLiteral("/") + source.fileName)
        : SftpUploadPolicy::joinRemotePath(targetDir, source.fileName);

    const int panelW = width();
    const bool narrowPanel = (panelW > 0 && panelW < 420);
    const int maxDialogW = (panelW > 200) ? qBound(220, panelW - 16, 460) : 460;
    const int minDialogW = qMin(maxDialogW, narrowPanel ? 220 : 380);

    QDialog dlg(this);
    dlg.setWindowFlags(dlg.windowFlags() & ~Qt::WindowContextHelpButtonHint);
    dlg.setWindowTitle(tr("File Already Exists"));
    dlg.setMinimumWidth(minDialogW);
    dlg.setMaximumWidth(maxDialogW);

    QVBoxLayout *mainLayout = new QVBoxLayout(&dlg);
    mainLayout->setContentsMargins(narrowPanel ? 12 : 16, narrowPanel ? 12 : 16, narrowPanel ? 12 : 16, narrowPanel ? 12 : 14);
    mainLayout->setSpacing(narrowPanel ? 8 : 12);

    QHBoxLayout *headerLayout = new QHBoxLayout();
    headerLayout->setSpacing(narrowPanel ? 8 : 12);

    QLabel *iconLabel = new QLabel(&dlg);
    QIcon warnIcon = dlg.style()->standardIcon(QStyle::SP_MessageBoxWarning, nullptr, &dlg);
    const int iconPx = narrowPanel ? 24 : 32;
    iconLabel->setPixmap(warnIcon.pixmap(iconPx, iconPx));
    iconLabel->setAlignment(Qt::AlignTop | Qt::AlignHCenter);
    iconLabel->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    headerLayout->addWidget(iconLabel);

    QString headline;
    if(typeMismatch) {
        headline = source.isDir
            ? tr("A file named \"%1\" already exists in \"%2\" and cannot be overwritten by a folder.").arg(source.fileName, targetDir)
            : tr("A folder named \"%1\" already exists in \"%2\" and cannot be overwritten by a file.").arg(source.fileName, targetDir);
    }else if(source.isDir) {
        headline = tr("A folder named \"%1\" already exists in \"%2\".\nDo you want to overwrite existing files inside it?").arg(source.fileName, targetDir);
    }else{
        headline = tr("A file named \"%1\" already exists in \"%2\".\nDo you want to overwrite it?").arg(source.fileName, targetDir);
    }

    QLabel *msgLabel = new QLabel(headline, &dlg);
    msgLabel->setWordWrap(true);
    msgLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    msgLabel->setToolTip(targetPath);
    headerLayout->addWidget(msgLabel, 1);
    mainLayout->addLayout(headerLayout);

    QFrame *infoFrame = new QFrame(&dlg);
    infoFrame->setFrameShape(QFrame::StyledPanel);
    infoFrame->setFrameShadow(QFrame::Plain);

    auto formatTime = [](const QDateTime &dt) -> QString {
        return dt.isValid() ? dt.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")) : QStringLiteral("-");
    };
    auto formatKindAndSize = [&](bool isDir, qint64 sz, bool compact) -> QString {
        if(isDir) {
            return tr("Folder");
        }
        if(compact) {
            return SftpUploadPolicy::formatByteSize(sz);
        }
        return QStringLiteral("%1 (%2 B)").arg(SftpUploadPolicy::formatByteSize(sz), QLocale().toString(sz));
    };

    const QString sourceRole = isDownload ? tr("Remote (Download)") : tr("Local (Upload)");
    const QString existingRole = isDownload ? tr("Local (Existing)") : tr("Remote (Existing)");

    if(narrowPanel) {
        QVBoxLayout *compactLayout = new QVBoxLayout(infoFrame);
        compactLayout->setContentsMargins(8, 6, 8, 6);
        compactLayout->setSpacing(4);
        QLabel *srcLbl = new QLabel(
            QStringLiteral("<b>%1:</b> %2  |  %3")
                .arg(sourceRole.toHtmlEscaped(),
                     formatKindAndSize(source.isDir, source.size, true).toHtmlEscaped(),
                     formatTime(source.modified).toHtmlEscaped()),
            infoFrame);
        srcLbl->setWordWrap(true);
        QLabel *dstLbl = new QLabel(
            QStringLiteral("<b>%1:</b> %2  |  %3")
                .arg(existingRole.toHtmlEscaped(),
                     formatKindAndSize(existing.isDir, existing.size, true).toHtmlEscaped(),
                     formatTime(existing.modified).toHtmlEscaped()),
            infoFrame);
        dstLbl->setWordWrap(true);
        compactLayout->addWidget(srcLbl);
        compactLayout->addWidget(dstLbl);
    }else{
        QGridLayout *grid = new QGridLayout(infoFrame);
        grid->setContentsMargins(10, 8, 10, 8);
        grid->setHorizontalSpacing(14);
        grid->setVerticalSpacing(6);

        QLabel *hdrSource = new QLabel(tr("Source"), infoFrame);
        QLabel *hdrSize = new QLabel(tr("Size"), infoFrame);
        QLabel *hdrModified = new QLabel(tr("Modified"), infoFrame);
        QFont boldFont = hdrSource->font();
        boldFont.setBold(true);
        hdrSource->setFont(boldFont);
        hdrSize->setFont(boldFont);
        hdrModified->setFont(boldFont);

        grid->addWidget(hdrSource, 0, 0);
        grid->addWidget(hdrSize, 0, 1);
        grid->addWidget(hdrModified, 0, 2);

        grid->addWidget(new QLabel(sourceRole, infoFrame), 1, 0);
        grid->addWidget(new QLabel(formatKindAndSize(source.isDir, source.size, false), infoFrame), 1, 1);
        grid->addWidget(new QLabel(formatTime(source.modified), infoFrame), 1, 2);

        grid->addWidget(new QLabel(existingRole, infoFrame), 2, 0);
        grid->addWidget(new QLabel(formatKindAndSize(existing.isDir, existing.size, false), infoFrame), 2, 1);
        grid->addWidget(new QLabel(formatTime(existing.modified), infoFrame), 2, 2);

        grid->setColumnStretch(1, 1);
        grid->setColumnStretch(2, 1);
    }
    mainLayout->addWidget(infoFrame);

    if(!source.isDir && !existing.isDir) {
        const qint64 localSize = isDownload ? existing.size : source.size;
        const qint64 remoteSize = isDownload ? source.size : existing.size;
        const QDateTime localTime = isDownload ? existing.modified : source.modified;
        const QDateTime remoteTime = isDownload ? source.modified : existing.modified;
        QStringList hints;
        if(localTime.isValid() && remoteTime.isValid()) {
            const qint64 diffSec = remoteTime.secsTo(localTime);
            if(diffSec > 1) {
                hints.append(tr("Local file is newer"));
            }else if(diffSec < -1) {
                hints.append(tr("Remote file is newer"));
            }else{
                hints.append(tr("Same modification time"));
            }
        }
        if(localSize > remoteSize) {
            hints.append(tr("Local file is larger"));
        }else if(localSize < remoteSize) {
            hints.append(tr("Remote file is larger"));
        }else{
            hints.append(tr("Same file size"));
        }
        if(!hints.isEmpty()) {
            QLabel *hintLabel = new QLabel(hints.join(QStringLiteral("  |  ")), &dlg);
            hintLabel->setWordWrap(true);
            QPalette pal = hintLabel->palette();
            pal.setColor(QPalette::WindowText, pal.color(QPalette::Disabled, QPalette::WindowText));
            hintLabel->setPalette(pal);
            mainLayout->addWidget(hintLabel);
        }
    }

    QCheckBox *chkApplyAll = nullptr;
    if(remainingConflicts > 1 && !typeMismatch) {
        chkApplyAll = new QCheckBox(tr("Apply to all remaining conflicts (%1)").arg(remainingConflicts), &dlg);
        mainLayout->addWidget(chkApplyAll);
    }

    QHBoxLayout *btnLayout = new QHBoxLayout();
    btnLayout->setSpacing(narrowPanel ? 6 : 8);
    btnLayout->addStretch(1);

    QPushButton *btnOverwrite = new QPushButton(tr("Overwrite"), &dlg);
    QPushButton *btnSkip = new QPushButton(tr("Skip"), &dlg);
    QPushButton *btnCancel = new QPushButton(tr("Cancel"), &dlg);

    if(typeMismatch) {
        btnOverwrite->setEnabled(false);
        btnOverwrite->setVisible(false);
        btnSkip->setDefault(true);
    }else{
        btnOverwrite->setDefault(true);
    }

    btnLayout->addWidget(btnOverwrite);
    btnLayout->addWidget(btnSkip);
    btnLayout->addWidget(btnCancel);
    mainLayout->addLayout(btnLayout);

    QObject::connect(btnOverwrite, &QPushButton::clicked, &dlg, [&]() {
        result.action = SftpConflictAction::Overwrite;
        dlg.accept();
    });
    QObject::connect(btnSkip, &QPushButton::clicked, &dlg, [&]() {
        result.action = SftpConflictAction::Skip;
        dlg.accept();
    });
    QObject::connect(btnCancel, &QPushButton::clicked, &dlg, [&]() {
        result.action = SftpConflictAction::Cancel;
        dlg.reject();
    });

    centerDialogInPanel(&dlg);

    if(dlg.exec() != QDialog::Accepted) {
        result.action = SftpConflictAction::Cancel;
        result.applyToAll = false;
        return result;
    }

    result.applyToAll = (chkApplyAll != nullptr && chkApplyAll->isChecked());
    return result;
}

void QWoSftpWidget::finishUploadCheck(const PendingUploadBatch &batch, const QHash<QString, SftpRemoteEntry> &remoteEntries)
{
    if(batch.remoteDir.isEmpty() || batch.files.isEmpty()) {
        return;
    }

    QList<SftpUploadCandidate> candidates;
    candidates.reserve(batch.files.size());
    for(const QFileInfo &fi : batch.files) {
        SftpUploadCandidate cand;
        cand.localPath = fi.absoluteFilePath();
        cand.fileName = fi.fileName();
        cand.isDir = fi.isDir();
        cand.size = fi.isDir() ? 0 : fi.size();
        cand.modified = fi.lastModified();
        candidates.append(cand);
    }

    SftpUploadPlanResult plan = SftpUploadPolicy::resolveUploadBatch(
        batch.remoteDir,
        candidates,
        remoteEntries,
        [this, &batch](const SftpUploadCandidate &local, const SftpRemoteEntry &remote, int remainingConflicts) {
            return promptUploadConflict(batch.remoteDir, local, remote, remainingConflicts);
        });

    if(plan.cancelled || plan.tasks.isEmpty()) {
        return;
    }

    if(!canTransfer()) {
        return;
    }

    QStringList same;
    for(const SftpPlannedUpload &task : plan.tasks) {
        if(!m_transfer->addTask(task.localPath, task.remotePath, task.isDir, false, task.isAppend, task.allowOverwrite)) {
            same.append(task.localPath);
        }
    }
    if(!same.isEmpty()) {
        QString msg = same.join('\n');
        showPanelMessage(QMessageBox::Information, tr("Upload information"),
                         tr("The following files are already in the transfer queue:") + "\n" + msg);
    }
}

void QWoSftpWidget::runUploadTask(const QList<QFileInfo> &lsfi)
{
    QList<QFileInfo> validFiles;
    QSet<QString> seen;
    for(const QFileInfo &fi : lsfi) {
        if(!fi.exists()) {
            continue;
        }
        const QString name = fi.fileName();
        if(name.isEmpty() || name == QStringLiteral(".") || name == QStringLiteral("..")) {
            continue;
        }
        const QString canonical = QDir::cleanPath(fi.absoluteFilePath());
        if(seen.contains(canonical)) {
            continue;
        }
        seen.insert(canonical);
        validFiles.append(fi);
    }
    if(validFiles.isEmpty()) {
        return;
    }
    if(!canTransfer()) {
        return;
    }

    const QString targetDir = m_remoteModel ? m_remoteModel->path() : QString();
    if(targetDir.isEmpty()) {
        showPanelMessage(QMessageBox::Information, tr("Upload information"), tr("Remote directory is not ready yet."));
        return;
    }

    PendingUploadBatch batch;
    batch.remoteDir = targetDir;
    batch.files = validFiles;

    if(m_sftp == nullptr) {
        showPanelMessage(QMessageBox::Warning, tr("Upload paused"),
                         tr("Cannot verify existing remote files because the SFTP session is not connected. Upload cancelled to prevent accidental overwrite."));
        return;
    }

    QStringList names;
    names.reserve(validFiles.size());
    for(const QFileInfo &fi : validFiles) {
        names.append(fi.fileName());
    }

    const int checkId = ++m_uploadCheckSeq;
    m_pendingUploads.insert(checkId, batch);
    QVariantMap dm;
    dm.insert("uploadCheckId", checkId);
    sftpGet()->statFiles(targetDir, names, dm);
}

void QWoSftpWidget::runUploadTask(const QStringList &lsf)
{
    QList<QFileInfo> files;
    files.reserve(lsf.size());
    for(const QString &path : lsf) {
        QFileInfo fi(path);
        if(fi.exists()) {
            files.append(fi);
        }
    }
    runUploadTask(files);
}

QString QWoSftpWidget::sessionHexString() const
{
    return m_target.toUtf8().toHex();
}

QKxBubbleSyncWidget *QWoSftpWidget::bubbleSyncGet()
{
    if(m_bubbleSync == nullptr) {
        m_bubbleSync = new QKxBubbleSyncWidget();
    }
    return m_bubbleSync;
}


void QWoSftpWidget::resetTransferGeometry()
{
    if(m_transfer == nullptr) {
        return;
    }
    const QSize sz = this->size();
    const int preferW = transferPreferWidth();
    if(m_transfer->minimumWidth() != preferW || m_transfer->maximumWidth() != preferW) {
        m_transfer->setFixedWidth(preferW);
    }
    QSize tsz = m_transfer->size();
    if(tsz.height() <= 0) {
        tsz = m_transfer->sizeHint();
    }
    const int maxH = qMax(120, sz.height() - 12);
    QRect rt(0, 0, preferW, qMin(tsz.height(), maxH));
    rt.moveCenter(QPoint(sz.width() / 2, sz.height() / 2));
    if(rt.left() < 0) {
        rt.moveLeft(0);
    }
    if(rt.top() < 0) {
        rt.moveTop(0);
    }
    if(m_transfer->geometry() != rt) {
        m_transfer->setGeometry(rt);
    }
}

int QWoSftpWidget::transferPreferWidth()
{
    const QSize sz = this->size();
    if(sz.width() <= 0) {
        return TRANSFER_MIN_WIDTH;
    }
    int w = sz.width() - 16;
    if(w > TRANSFER_MAX_WIDTH) {
        return TRANSFER_MAX_WIDTH;
    }
    if(w < TRANSFER_MIN_WIDTH) {
        return qMax(120, sz.width() - 8);
    }
    return w;
}

QWoSshFtp *QWoSftpWidget::sftpGet()
{
    if(m_sftp == nullptr) {
        qDebug() << "broken now";
        m_sftp = QWoSshFactory::instance()->createSftp();
        QObject::connect(m_sftp, SIGNAL(dirOpen(QString,QVariantList,QVariantMap)), m_remoteModel, SLOT(onDirOpen(QString,QVariantList,QVariantMap)));
        QObject::connect(m_sftp, SIGNAL(connectionFinished(bool)), this, SLOT(onConnectionFinished(bool)));
        QObject::connect(m_sftp, SIGNAL(connectionStart()), this, SLOT(onConnectionStart()));
        QObject::connect(m_sftp, SIGNAL(finishArrived(int)), this, SLOT(onFinishArrived(int)));
        QObject::connect(m_sftp, SIGNAL(errorArrived(QString,QVariantMap)), this, SLOT(onErrorArrived(QString,QVariantMap)));
        QObject::connect(m_sftp, SIGNAL(passwordArrived(QString,QByteArray)), this, SLOT(onPasswordArrived(QString,QByteArray)));
        QObject::connect(m_sftp, SIGNAL(inputArrived(QString,QString,bool)), this, SLOT(onInputArrived(QString,QString,bool)));

        QObject::connect(m_sftp, SIGNAL(commandStart(int,QVariantMap)), this, SLOT(onCommandStart(int,QVariantMap)));
        QObject::connect(m_sftp, SIGNAL(commandFinish(int,QVariantMap)), this, SLOT(onCommandFinish(int,QVariantMap)));

        m_sftp->start(m_target, m_gid);
    }
    return m_sftp;
}

void QWoSftpWidget::onRemoteContextMenuRequested(const QPoint& pos)
{
    QList<FileInfo> lsfi = remoteSelections();

    QMenu menu(this);
    if(lsfi.isEmpty()) {
        menu.addAction(tr("Select all"), this, SLOT(onRemoteMenuSelectAll()));
        menu.addAction(QIcon("../private/skins/black/back3.png"), tr("&Back"), this, SLOT(onRemoteMenuReturnTopDirectory()), QKeySequence(Qt::Key_Backspace));
        menu.addAction(QIcon("../private/skins/black/reload.png"), tr("Refresh"), this, SLOT(onRemoteMenuReloadDirectory()), QKeySequence(Qt::Key_F5));
        menu.addAction(QIcon("../private/skins/black/home.png"), tr("Home Directory"), this, SLOT(onRemoteMenuGoHomeDirectory()));
        menu.addAction(QIcon("../private/skins/black/mkdir.png"), tr("&Create Directory"), this, SLOT(onRemoteMenuCreateDirectory()));
        menu.addAction(QIcon("../private/skins/black/file.png"), tr("&Create File"), this, SLOT(onRemoteMenuCreateFile()));
        if(m_bAssist){
            menu.addAction(QIcon("../private/skins/black/upload2.png"), tr("Upload"), this, SLOT(onRemoteMenuUpload()));
        }
    }else{
        FileInfo fi = lsfi.at(0);
        menu.addAction(tr("Deselect all"), this, SLOT(onRemoteMenuDeselectAll()));
        menu.addAction(QIcon("../private/skins/black/back3.png"), tr("&Back"), this, SLOT(onRemoteMenuReturnTopDirectory()), QKeySequence(Qt::Key_Backspace));
        menu.addAction(QIcon("../private/skins/black/reload.png"), tr("Refresh"), this, SLOT(onRemoteMenuReloadDirectory()), QKeySequence(Qt::Key_F5));
        menu.addAction(QIcon("../private/skins/black/home.png"), tr("Home Directory"), this, SLOT(onRemoteMenuGoHomeDirectory()));
        menu.addAction(QIcon("../private/skins/black/mkdir.png"), tr("&Create Directory"), this, SLOT(onRemoteMenuCreateDirectory()));
        menu.addAction(QIcon("../private/skins/black/file.png"), tr("&Create File"), this, SLOT(onRemoteMenuCreateFile()));
        menu.addAction(QIcon("../private/skins/black/rmfile.png"), tr("&Delete selections"), this, SLOT(onRemoteMenuRemoveSelection()), QKeySequence(Qt::Key_Delete));
        menu.addAction(QIcon("../private/skins/black/permission.png"), tr("Modify the permission"), this, SLOT(onRemoteModifyItemPermission()));
        if(lsfi.length() == 1) {
            menu.addAction(tr("Rename"), this, SLOT(onRemoteMenuRename()), QKeySequence(Qt::Key_F2));
            if(fi.isFile()) {
                menu.addAction(tr("&Edit file content"), this, SLOT(onRemoteMenuEditFileContent()));
                menu.addAction(tr("&Open file"), this, SLOT(onRemoteMenuOpenFile()));
            }
        }
        menu.addAction(tr("Move to other directory"), this, SLOT(onRemoteMenuMoveToOtherDirectory()));
        if(fi.isDir()) {
            menu.addAction(QIcon("../private/skins/black/enter.png"), tr("Enter"), this, SLOT(onRemoteMenuEnterDirectory()));
            if(m_isUltimate) {
                menu.addAction(QIcon("../private/skins/black/download2.png"), tr("Download"), this, SLOT(onRemoteMenuDownload()));
            }
        }else if(fi.isFile()){
            menu.addAction(QIcon("../private/skins/black/download2.png"), tr("Download"), this, SLOT(onRemoteMenuDownload()));
        }else if(fi.isLink()) {
            menu.addAction(QIcon("../private/skins/black/enter3.png"), tr("Try Enter"), this, SLOT(onRemoteMenuTryEnterDirectory()));
        }
        if(m_bAssist){
            menu.addAction(QIcon("../private/skins/black/upload2.png"), tr("Upload"), this, SLOT(onRemoteMenuUpload()));
        }
    }
    menu.addAction(QIcon("../private/skins/black/multiplex.png"), tr("New Session Multiplex"), this, SLOT(onNewSessionMultiplex()));
    if(m_bAssist) {
        menu.addAction(tr("Close"), this, SLOT(onForceToCloseThisSession()));
    }
    menu.exec(QCursor::pos());
}

void QWoSftpWidget::onRemoteMenuSelectAll()
{
    m_remote->selectAll();
}

void QWoSftpWidget::onRemoteMenuDeselectAll()
{
    m_remote->clearSelection();
}

void QWoSftpWidget::onFinishArrived(int code)
{
    //qDebug() << "exitcode" << code;
    m_pendingUploads.clear();
    if(m_bexit) {
        return;
    }
    if(m_bAssist && m_initFailed) {
        if(m_loading) {
            m_loading->hide();
        }
        return;
    }
    if(m_mask && m_mask->isVisible()) {
        return;
    }
    if(m_transfer) {
        m_transfer->release();
    }

    if(m_mask == nullptr) {
        m_mask = new QWoTermMask(this);
        QObject::connect(m_mask, SIGNAL(aboutToClose(QCloseEvent*)), this, SLOT(onForceToCloseThisSession()));
        QObject::connect(m_mask, SIGNAL(reconnect()), this, SLOT(onSessionReconnect()));
    }
    m_mask->setGeometry(0, 0, width(), height());
    m_mask->show();
    m_loading->hide();
}

void QWoSftpWidget::onErrorArrived(const QString &err, const QVariantMap& userData)
{
    if(m_bexit) {
        return;
    }
    if(m_bAssist && userData.value("sftpInitFailed").toBool()) {
        m_initFailed = true;
        if(m_loading) {
            m_loading->hide();
        }
        emit sftpInitFailed(err);
        return;
    }
    QKxMessageBox::warning(this, tr("Error"), err);
}

void QWoSftpWidget::onInputArrived(const QString &title, const QString &prompt, bool visible)
{
    showPasswordInput(title, prompt, visible);
}

void QWoSftpWidget::onPasswordArrived(const QString &host, const QByteArray &pass)
{
    if(m_savePassword) {
        QWoSshConf::instance()->updatePassword(host, pass);
    }
}

void QWoSftpWidget::onPasswordInputResult(const QString &pass, bool isSave)
{
    m_passInputPending = false;
    m_savePassword = isSave;
    if(m_sftp) {
        m_sftp->setInputResult(pass);
    }
}

void QWoSftpWidget::onSessionReconnect()
{
    reconnect();
}

void QWoSftpWidget::onForceToCloseThisSession()
{
    deleteLater();
}

void QWoSftpWidget::onLocalItemDoubleClicked(const QModelIndex &idx)
{
    QFileInfo fi = m_localModel->fileInfo(idx);
    if(fi.fileName() == "..") {
        QString path = m_localModel->path();
        if(path.isEmpty()) {
            return;
        }
        QFileInfo fi(path);
        if(fi.isRoot()) {
            m_localModel->setHome();
        }else{
            QString path=fi.absolutePath();
            m_localModel->setPath(path);
        }
        return;
    }
    if(fi.isDir()) {
        QString path = fi.absoluteFilePath();
        m_localModel->setPath(path);
    }else if(fi.isFile()) {
        if(QWoSetting::allowSftpToOpenFile()){
            if(!confirmOpenPotentiallyExecutableFile(this, fi.absoluteFilePath())) {
                return;
            }
            if(!QDesktopServices::openUrl(QUrl::fromLocalFile(fi.absoluteFilePath()))){
                QKxMessageBox::information(this, tr("Open file"), tr("Failed to open:")+fi.fileName());
            }
        }
    }
}

void QWoSftpWidget::onLocalContextMenuRequested(const QPoint &pos)
{
    QList<QFileInfo> lsfi = localSelections();
    QMenu menu(this);
    if(lsfi.isEmpty()) {
        menu.addAction(tr("Select all"), this, SLOT(onLocalMenuSelectAll()));
        menu.addAction(QIcon("../private/skins/black/back3.png"), tr("&Back"), this, SLOT(onLocalMenuReturnTopDirectory()), QKeySequence(Qt::Key_Backspace));
        menu.addAction(QIcon("../private/skins/black/reload.png"), tr("Refresh"), this, SLOT(onLocalMenuReloadDirectory()), QKeySequence(Qt::Key_F5));
        menu.addAction(QIcon("../private/skins/black/home.png"), tr("Home directory"), this, SLOT(onLocalMenuGoHomeDirectory()));
        menu.addAction(QIcon("../private/skins/black/mkdir.png"), tr("&Create directory"), this, SLOT(onLocalMenuCreateDirectory()));
    }else{
        QFileInfo fi = lsfi.at(0);

        menu.addAction(tr("Deselect all"), this, SLOT(onLocalMenuDeselectAll()));
        if(lsfi.size() == 1) {
            menu.addAction(tr("Rename"), this, SLOT(onLocalMenuFileRename()), QKeySequence(Qt::Key_F2));
        }
        menu.addAction(QIcon("../private/skins/black/back3.png"), tr("&Back"), this, SLOT(onLocalMenuReturnTopDirectory()), QKeySequence(Qt::Key_Backspace));
        menu.addAction(QIcon("../private/skins/black/reload.png"), tr("Refresh"), this, SLOT(onLocalMenuReloadDirectory()), QKeySequence(Qt::Key_F5));
        menu.addAction(QIcon("../private/skins/black/home.png"), tr("Home directory"), this, SLOT(onLocalMenuGoHomeDirectory()));
        menu.addAction(QIcon("../private/skins/black/mkdir.png"), tr("&Create directory"), this, SLOT(onLocalMenuCreateDirectory()));
        menu.addAction(QIcon("../private/skins/black/rmfile.png"), tr("&Delete selections"), this, SLOT(onLocalMenuRemoveSelection()), QKeySequence(Qt::Key_Delete));
        if(fi.isDir()) {
            menu.addAction(QIcon("../private/skins/black/enter.png"), tr("Enter"), this, SLOT(onLocalMenuEnterDirectory()));
        }else if(fi.isSymLink()) {
            menu.addAction(QIcon("../private/skins/black/enter3.png"), tr("Try enter"), this, SLOT(onLocalMenuTryEnterDirectory()));
        }else if(fi.isFile()) {
            menu.addAction(tr("&Open file"), this, SLOT(onLocalMenuOpenFile()));
        }
        menu.addAction(QIcon("../private/skins/black/upload2.png"), tr("Upload"), this, SLOT(onLocalMenuUpload()));

    }
    QPoint pt = QCursor::pos();
    menu.exec(pt);
}

void QWoSftpWidget::onLocalMenuDeselectAll()
{
    m_local->clearSelection();
}

void QWoSftpWidget::onLocalMenuFileRename()
{
    QList<QFileInfo> lsfi = localSelections();
    if(lsfi.size() != 1) {
        return;
    }
    QFileInfo fi = lsfi.at(0);
    QString path = fi.absolutePath();
    QWoSftpRenameDialog dlg(path, fi.fileName(), this);
    if(dlg.exec() == QDialog::Accepted+1) {
        QString pathOld = path + "/" + fi.fileName();
        QString pathNew = dlg.pathResult();
        int idx = pathNew.lastIndexOf('/');
        if(idx > 0) {
            QDir d;
            if(!d.mkpath(pathNew.left(idx))) {
                QKxMessageBox::information(this, tr("Failure"), tr("Failed to rename file for no permission to make path."));
                return;
            }
        }
        if(QFile::rename(pathOld, pathNew)) {
            onLocalMenuReloadDirectory();
        }
    }
}

void QWoSftpWidget::onLocalMenuSelectAll()
{
    m_local->selectAll();
}

void QWoSftpWidget::onLocalMenuReturnTopDirectory()
{
    QString path = m_localModel->path();
    if(path.isEmpty()) {
        m_localModel->setHome();
        return;
    }
    QFileInfo fi(path);
    if(fi.isRoot()) {
        m_localModel->setHome();
    }else{
        QString path = fi.absolutePath();
        m_localModel->setPath(path);
    }
}

void QWoSftpWidget::onLocalMenuGoHomeDirectory()
{
    m_localModel->setHome();
}

void QWoSftpWidget::onLocalMenuReloadDirectory()
{
    QString path = ui->localPath->text();
    m_localModel->setPath(path);
}

void QWoSftpWidget::onLocalMenuCreateDirectory()
{
    QInputDialog input(this);
    input.setWindowFlags(input.windowFlags() & ~Qt::WindowContextHelpButtonHint);
    input.setMinimumWidth(350);
    input.setWindowTitle(tr("directory name"));
    input.setLabelText(tr("Please input a directory name"));
    int err = input.exec();
    if(err == 0) {
        return;
    }
    QString name = input.textValue();
    if(name.isEmpty()) {
        QKxMessageBox::message(this, tr("information"), tr("the new directory name should be empty!"));
        return;
    }
    QString path = ui->localPath->text();
    if(path.isEmpty()) {
        return;
    }
    QDir d(path);
    if(d.mkdir(name)) {
        m_localModel->reload();
    }
}

void QWoSftpWidget::onLocalMenuRemoveSelection()
{
    QList<QFileInfo> lsfi = localSelections();
    if(lsfi.isEmpty()) {
        QKxMessageBox::warning(this, "delete", "no selection?", QMessageBox::Ok|QMessageBox::No);
        return;
    }
    if(QKxMessageBox::information(this, tr("Remove file"), tr("After deleting the file, it will not be recoverable. Please confirm whether to continue deleting the file."), QMessageBox::Yes|QMessageBox::No) != QMessageBox::Yes) {
        return;
    }
    for(int i = 0; i < lsfi.length(); i++) {
        QFileInfo fi = lsfi.at(i);
        if(fi.isDir()) {
            QWoUtils::removeDirectory(fi.absoluteFilePath());
        }else {
            QFile::remove(fi.absoluteFilePath());
        }
    }
    m_localModel->reload();
}

void QWoSftpWidget::onLocalMenuEnterDirectory()
{
    QModelIndex idx = m_local->currentIndex();
    if(!idx.isValid()) {
        return;
    }
    QFileInfo fi = m_localModel->fileInfo(idx);
    if(fi.isDir()) {
        QString path = fi.absoluteFilePath();
        m_localModel->setPath(path);
    }
}

void QWoSftpWidget::onLocalMenuTryEnterDirectory()
{
    onLocalMenuEnterDirectory();
}

void QWoSftpWidget::onLocalMenuOpenFile()
{
    QModelIndex idx = m_local->currentIndex();
    if(!idx.isValid()) {
        return;
    }
    QFileInfo fi = m_localModel->fileInfo(idx);
    if(!QDesktopServices::openUrl(QUrl::fromLocalFile(fi.absoluteFilePath()))) {
        QKxMessageBox::information(this, tr("Open file"), tr("Failed to open file:")+fi.fileName());
    }
}

void QWoSftpWidget::onLocalMenuUpload()
{
    if(!canTransfer()) {
        return;
    }
    QList<QFileInfo> lsfi = localSelections();
    runUploadTask(lsfi);
}

void QWoSftpWidget::onLocalResetModel()
{
    for(int i = 0; i < 3;i++) {
        m_local->resizeColumnToContents(i);
    }
}

void QWoSftpWidget::onLocalPathReturnPressed()
{
    QString path = ui->localPath->text();
    if(path.startsWith('~')) {
        path.replace(0, 1, QDir::homePath());
    }
    QString pathHit = m_localModel->path();
    if(path == pathHit) {
        return;
    }
    if(path.isEmpty()) {
        m_localModel->setHome();
    }else{
        QFileInfo fi(path);
        if(!fi.exists()) {
            QKxMessageBox::message(this, tr("Input error"), tr("The directory entered does not exist."), false);
            return;
        }
        if(fi.isDir()) {
            QString path = fi.absoluteFilePath();
            m_localModel->setPath(path);
        }else{
            QString path = fi.path();
            m_localModel->setPath(path);
        }
    }
}

void QWoSftpWidget::onRemoteItemDoubleClicked(const QModelIndex &idx)
{
    FileInfo fi = idx.data(ROLE_FILEINFO).value<FileInfo>();
    qDebug() << "server:" << fi.name;
    if(fi.isDir()) {
        QString path = m_remoteModel->path() + "/" + fi.name;
        openDir(path);
    }else if(fi.isFile()) {
        if(QWoSetting::allowSftpToOpenFile()) {
            onRemoteMenuOpenFile();
        }
    }
}

void QWoSftpWidget::onRemoteMenuReturnTopDirectory()
{
    QString path = QDir::cleanPath(m_remoteModel->path() + "/..");
    openDir(path);
}

void QWoSftpWidget::onRemoteMenuGoHomeDirectory()
{
    openDir("~");
}

void QWoSftpWidget::onRemoteMenuReloadDirectory()
{
    QString path = m_remoteModel->path();
    openDir(path);
}

void QWoSftpWidget::onRemoteMenuCreateDirectory()
{
    QWoSftpNameDialog dlg("", this);
    dlg.setWindowTitle(tr("File name"));
    dlg.exec();
    QString fileName = dlg.result();
    if(fileName.isEmpty()) {
        return;
    }
    bool isPrivate = dlg.isPrivate();
    QString path = m_remoteModel->path();
    path = QDir::cleanPath(path + "/" + fileName);
    mkDir(path, isPrivate ? 0x1C0 : 0x1FF);
}

void QWoSftpWidget::onRemoteMenuCreateFile()
{
    QWoSftpNameDialog dlg("", this);
    dlg.setWindowTitle(tr("File name"));
    dlg.setPrivateButtonVisible(false);
    dlg.exec();
    QString fileName = dlg.result();
    if(fileName.isEmpty()) {
        return;
    }
    bool isPrivate = dlg.isPrivate();
    QString path = m_remoteModel->path();
    path = QDir::cleanPath(path + "/" + fileName);

    QVariantMap dm;
    dm.insert("command", "createFile");
    dm.insert("path", path);
    dm.insert("filePermission", isPrivate ? 0x1C0 : 0x1FF);
    sftpGet()->writeFileContent(path, "", dm);
}

void QWoSftpWidget::onRemoteMenuRemoveSelection()
{
    auto lsfi = remoteSelections();
    if(lsfi.isEmpty()) {
        return;
    }
    if(QKxMessageBox::information(this, tr("Remove file"), tr("After deleting the file, it will not be recoverable. Please confirm whether to continue deleting the file."), QMessageBox::Yes|QMessageBox::No) != QMessageBox::Yes) {
        return;
    }
    for(auto it = lsfi.begin(); it != lsfi.end(); it++){
        const FileInfo& fi = *it;
        if(fi.name == "." || fi.name == "..") {
            continue;
        }
        QString path = m_remoteModel->path();
        path = QDir::cleanPath(path+"/"+fi.name);
        if(fi.isDir()){
            rmDir(path);
        }else{
            unlink(path);
        }
    }
}

void QWoSftpWidget::onRemoteModifyItemPermission()
{
    auto lsfi = remoteSelections();
    if(lsfi.isEmpty()) {
        return;
    }
    const FileInfo& fi = lsfi.first();
    QString path = m_remoteModel->path();
    QString filePath = QDir::cleanPath(path+"/"+fi.name);
    QWoSftpPermissionDialog dlg(filePath, fi.permission, this);
    if(dlg.exec() == QDialog::Accepted+1) {
        bool subdirs;
        int perm = dlg.permssionResult(&subdirs);
        if(lsfi.length() > 1 && QKxMessageBox::information(this, tr("Permission information"), tr("Have other files also been modified with the same access permissions?"), QMessageBox::Yes|QMessageBox::No) == QMessageBox::Yes) {
            for(auto it = lsfi.begin(); it != lsfi.end(); it++) {
                const FileInfo& fi = *it;
                QString filePath = QDir::cleanPath(path+"/"+fi.name);
                QVariantMap user;
                user.insert("command", "chmod");
                user.insert("path", filePath);
                user.insert("permission", perm);
                sftpGet()->chmod(filePath, perm, subdirs && fi.isDir(), user);
            }
        }else{
            QString filePath = QDir::cleanPath(path+"/"+fi.name);
            QVariantMap user;
            user.insert("command", "chmod");
            user.insert("path", filePath);
            user.insert("permission", perm);
            sftpGet()->chmod(filePath, perm, subdirs && fi.isDir(), user);
        }
    }
}

void QWoSftpWidget::onRemoteMenuEnterDirectory()
{
    QModelIndex idx = m_remote->currentIndex();
    if(!idx.isValid()) {
        return;
    }
    FileInfo fi = idx.data(ROLE_FILEINFO).value<FileInfo>();
    QString path = m_remoteModel->path();
    openDir(path + "/" + fi.name);
}

void QWoSftpWidget::onRemoteMenuTryEnterDirectory()
{
    onRemoteMenuEnterDirectory();
}

void QWoSftpWidget::onRemoteMenuDownload()
{
    if(!canTransfer()) {
        return;
    }
    QList<FileInfo> lsfi = remoteSelections();
    if(lsfi.isEmpty()) {
        return;
    }

    QString path = m_remoteModel->path();
    QString pathSave;
    if(m_bAssist){
        QString pathLast = QWoSetting::value("zmodem/lastPath").toString();
        pathSave = QFileDialog::getExistingDirectory(this, tr("Save directory"), pathLast);
        if(pathSave.isEmpty()) {
            return;
        }
    }else{
        pathSave = m_localModel->path();
        if(pathSave.isEmpty()) {
            showPanelMessage(QMessageBox::Information, tr("Parameter error"), tr("Please select directory to save it."));
            return;
        }
    }
    QWoSetting::setValue("zmodem/lastPath", pathSave);

    QList<SftpUploadCandidate> candidates;
    candidates.reserve(lsfi.size());
    for(const FileInfo &fi : lsfi) {
        if(fi.name.isEmpty() || fi.name == QLatin1String(".") || fi.name == QLatin1String("..")) {
            continue;
        }
        SftpUploadCandidate source;
        source.fileName = fi.name;
        source.isDir = fi.isDir();
        source.size = fi.isDir() ? 0 : fi.size;
        source.modified = fi.date;
        candidates.append(source);
    }

    const auto plan = SftpUploadPolicy::resolveDownloadBatch(
        path, pathSave, candidates,
        [this, &pathSave](const SftpUploadCandidate &source, const SftpRemoteEntry &existing, int remaining) {
            return promptTransferConflict(true, pathSave, source, existing, remaining);
        });
    if(plan.cancelled || plan.tasks.isEmpty() || !canTransfer()) {
        return;
    }

    QStringList same;
    for(const auto &task : plan.tasks) {
        if(!m_transfer->addTask(task.localPath, task.remotePath, task.isDir, true, task.isAppend, task.allowOverwrite)) {
            same.append(task.remotePath);
        }
    }
    if(!same.isEmpty()) {
        QString msg = same.join('\n');
        if(m_isUltimate) {
            showPanelMessage(QMessageBox::Information, tr("Download information"), tr("the follow files has exist:")+"\n"+msg);
        }else{
            showPanelMessage(QMessageBox::Information, tr("Download information"), tr("the follow files has exist or version restrictions:")+"\n"+msg);
        }
    }
}

void QWoSftpWidget::onRemoteMenuUpload()
{
    if(!canTransfer()) {
        return;
    }
    QString pathLast = QWoSetting::value("zmodem/lastPath").toString();
    QStringList files;
    if(m_isUltimate) {
        files = QFileDialog::getOpenFileNames(this, tr("Select files"), pathLast);
        if(files.isEmpty()) {
            return;
        }
    }else{
        QString fileLocal = QFileDialog::getOpenFileName(this, tr("Select File"), pathLast);
        if(fileLocal.isEmpty()) {
            return;
        }
        files.append(fileLocal);
    }
    QWoSetting::setValue("zmodem/lastPath", QFileInfo(files.first()).absolutePath());
    runUploadTask(files);
}

void QWoSftpWidget::onNewSessionMultiplex()
{
    QWoShower *shower = QWoMainWindow::instance()->shower();
    shower->openSftp(m_target, m_gid);
}

void QWoSftpWidget::onRemoteResetModel()
{
    for(int i = 0; i < 5;i++) {
        m_remote->resizeColumnToContents(i);
    }
}

void QWoSftpWidget::onRemotePathReturnPressed()
{
    QString path = ui->remotePath->text();
    QString pathHit = m_remoteModel->path();
    if(path == pathHit) {
        return;
    }
    if(path.isEmpty()) {
        openDir("/");
    }else if(m_sftp) {
        QVariantMap dm;
        dm.insert("path", path);
        dm.insert("customEnter", true);
        sftpGet()->fileInfo(path, dm);
    }
}

void QWoSftpWidget::onRemoteMenuRename()
{
    QList<FileInfo> lsfi = remoteSelections();
    if(lsfi.isEmpty()) {
        return;
    }
    if(lsfi.length() > 1) {
        return;
    }
    QString path = m_remoteModel->path();
    const FileInfo& fi = lsfi.takeFirst();
    if(fi.name == QLatin1String(".") || fi.name == QLatin1String("..")) {
        return;
    }
    QWoSftpRenameDialog dlg(path, fi.name, this);
    if(dlg.exec() == QDialog::Accepted+1) {
        QString pathOld = path + "/" + fi.name;
        QString pathNew = dlg.pathResult();
        QVariantMap user;
        user.insert("command", "rename");
        user.insert("pathOld", pathOld);
        user.insert("pathNew", pathNew);
        sftpGet()->rename(pathOld, pathNew, user);
    }
}

void QWoSftpWidget::onRemoteMenuMoveToOtherDirectory()
{
    QList<FileInfo> lsfi = remoteSelections();
    if(lsfi.isEmpty()) {
        return;
    }
    QString path = m_remoteModel->path();
    bool ok = false;
    QString pathSave = QInputDialog::getText(this, tr("Move file"), tr("Input a existing directory to save the selected file."), QLineEdit::Normal, path, &ok, Qt::Dialog|Qt::WindowCloseButtonHint);
    if(pathSave.isEmpty() || pathSave == path || ok == false) {
        return;
    }
    for(auto it = lsfi.begin(); it != lsfi.end(); it++) {
        const FileInfo& fi = *it;
        QString pathOld = path + "/" + fi.name;
        QString pathNew = pathSave + "/" + fi.name;
        QVariantMap user;
        user.insert("command", "moveFile");
        user.insert("pathOld", pathOld);
        user.insert("pathNew", pathNew);
        sftpGet()->rename(pathOld, pathNew, user);
    }
}

void QWoSftpWidget::onRemoteMenuEditFileContent()
{
    QList<FileInfo> lsfi = remoteSelections();
    if(lsfi.length() != 1) {
        return;
    }

    QString path = m_remoteModel->path();
    const FileInfo& fi = lsfi.first();
    if(fi.isDir()) {
        QKxMessageBox::message(this, tr("File information"), tr("Directory is not supported to edit."));
        return;
    }
    if(fi.size > MAX_EDIT_FILE_SIZE_SUPPORT) {
        QKxMessageBox::message(this, tr("File information"), tr("The file size exceeding 5M bytes is not supported."));
        return;
    }
    if(fi.size > MAX_EDIT_FILE_SIZE_CONFIRM) {
        if(QKxMessageBox::information(this, tr("File information"), tr("The target file exceeds 500K bytes. Do you want to continue editing?"), QMessageBox::Yes|QMessageBox::No) != QMessageBox::Yes) {
            return;
        }
    }
    if(!SftpUploadPolicy::isSafeSinglePathSegment(fi.name)) {
        QKxMessageBox::warning(this, tr("File information"), tr("Unsafe file name: %1").arg(fi.name));
        return;
    }
    QString filePath = QDir::cleanPath(path + "/" + fi.name);
    QString fileSave = QString("%1/pid%2-%3-%4").arg(QWoSetting::sftpCachePath()).arg(QCoreApplication::applicationPid()).arg(sessionHexString()).arg(fi.name);
    fileSave = QDir::toNativeSeparators(QDir::cleanPath(fileSave));
    QVariantMap user;
    user.insert("command", "editFile");
    user.insert("local", fileSave);
    user.insert("remote", filePath);

    sftpGet()->download(filePath, fileSave, QWoSshFtp::TP_Override, user);
}

void QWoSftpWidget::onRemoteMenuOpenFile()
{
    QList<FileInfo> lsfi = remoteSelections();
    if(lsfi.length() != 1) {
        return;
    }

    QString path = m_remoteModel->path();
    const FileInfo& fi = lsfi.first();
    if(fi.isDir()) {
        QKxMessageBox::message(this, tr("File information"), tr("Directory is not supported to view."));
        return;
    }
    if(fi.size > MAX_EDIT_FILE_SIZE_SUPPORT) {
        QKxMessageBox::message(this, tr("File information"), tr("The file size exceeding 5M bytes is not supported."));
        return;
    }
    if(fi.size > MAX_EDIT_FILE_SIZE_CONFIRM) {
        if(QKxMessageBox::information(this, tr("File information"), tr("The target file exceeds 500K bytes. Do you want to continue view?"), QMessageBox::Yes|QMessageBox::No) != QMessageBox::Yes) {
            return;
        }
    }
    if(!SftpUploadPolicy::isSafeSinglePathSegment(fi.name)) {
        QKxMessageBox::warning(this, tr("File information"), tr("Unsafe file name: %1").arg(fi.name));
        return;
    }
    QString filePath = QDir::cleanPath(path + "/" + fi.name);
    QString fileSave = QString("%1/pid%2-%3-%4").arg(QWoSetting::sftpViewPath()).arg(QCoreApplication::applicationPid()).arg(sessionHexString()).arg(fi.name);
    fileSave = QDir::toNativeSeparators(QDir::cleanPath(fileSave));
    QVariantMap user;
    user.insert("command", "viewFile");
    user.insert("local", fileSave);
    user.insert("remote", filePath);
    sftpGet()->download(filePath, fileSave, QWoSshFtp::TP_Override, user);
}

void QWoSftpWidget::onAdjustPosition()
{
    if(m_passInput) {
        if(!isVisible()) {
            m_passInput->hide();
            return;
        }
        QSize sz = m_passInput->minimumSize();
        if(sz.width() == 0 || sz.height() == 0) {
            sz = m_passInput->size();
        }
        QWidget *hostParent = m_passInput->parentWidget() ? m_passInput->parentWidget() : this;
        QRect rt(0, 0, sz.width(), sz.height());
        rt.moveCenter(QPoint(hostParent->width() / 2, hostParent->height() / 2));
        m_passInput->setGeometry(rt);
    }
}

void QWoSftpWidget::tryToSyncPath(const QString &_path)
{
    QVariant v = ui->btnFollow->property(SYNC_FOLLOW_FLAG);
    if(m_sftp && v.toBool()) {
        QString tmp = ui->remotePath->text();
        QString path = QDir::cleanPath(_path.trimmed());
        if(!path.isEmpty() && tmp != path) {
            openDir(path);
        }
    }
}

bool QWoSftpWidget::locateSshCurrentPath(bool silent)
{
    if(!m_sftp) {
        if(!silent) {
            QKxMessageBox::information(this, tr("Locate SSH Directory"),
                                       tr("SFTP session is not connected yet."));
        }
        return false;
    }
    QWoMainWindow *mw = QWoMainWindow::instance();
    const QString sshPath = mw ? mw->resolveSshCurrentPath(m_target, m_gid) : QString();
    if(sshPath.isEmpty()) {
        if(!silent) {
            QKxMessageBox::information(this, tr("Locate SSH Directory"),
                                       tr("Unable to detect the current directory from a matching SSH terminal.\n"
                                          "Make sure the corresponding SSH session is open and at a shell prompt."));
        }
        return false;
    }
    const QString cleanPath = QDir::cleanPath(sshPath.trimmed());
    if(cleanPath.isEmpty()) {
        return false;
    }
    openDir(cleanPath);
    if(mw) {
        mw->showTemporaryStatus(tr("SFTP synced to SSH directory: %1").arg(cleanPath), 2500);
    }
    return true;
}

void QWoSftpWidget::cleanupCache()
{
    static bool cleanup = false;
    if(!cleanup) {
        cleanup = true;
        QStringList paths = {QWoSetting::sftpCachePath(), QWoSetting::sftpViewPath()};
        for(int i = 0; i < paths.length(); i++) {
            QDir d(paths.at(i));
            QFileInfoList lsfi = d.entryInfoList(QDir::Files);
            for(auto it = lsfi.begin(); it != lsfi.end(); it++) {
                QFileInfo fi = *it;
                QString fileName = fi.fileName();
                int pos = fileName.indexOf('-');
                if(pos <= 0) {
                    continue;
                }
                QString pid = fileName.left(pos);
                if(!pid.startsWith("pid")) {
                    continue;
                }
                pid = pid.mid(3);
                qint64 ipid = pid.toLongLong();
                if(isActiveProcess(ipid)) {
                    continue;
                }
                QFile::remove(fi.absoluteFilePath());
            }
        }
    }
}

#ifdef Q_OS_WIN
#include <Windows.h>
bool QWoSftpWidget::isActiveProcess(qint64 pid)
{
    HANDLE hdl = OpenProcess(PROCESS_QUERY_INFORMATION, false, pid);
    if(hdl == NULL) {
        return false;
    }
    CloseHandle(hdl);
    return true;
}
#elif defined (Q_OS_MAC)
bool QWoSftpWidget::isActiveProcess(qint64 pid)
{
    static QList<qint64> pidsLive;
    static QList<qint64> pidsDead;
    if(pidsLive.contains(pid)) {
        return true;
    }
    if(pidsDead.contains(pid)) {
        return false;
    }
    QProcess proc;
    proc.setProcessEnvironment(QProcessEnvironment::systemEnvironment());
    QStringList args;
    QString cmd = QString("ps -p %1 && echo \"activeProcess\" || echo \"deadProcess\"").arg(pid);
    args << "-c" << cmd;
    proc.start("/bin/bash", args);
    proc.waitForFinished(1000);
    QByteArray code = proc.readAll();
    if(code.contains("activeProcess")) {
        pidsLive.append(pid);
        return true;
    }
    pidsDead.append(pid);
    return false;
}
#else
bool QWoSftpWidget::isActiveProcess(qint64 pid)
{
    QString path = QString("/proc/%1").arg(pid);
    return QFileInfo::exists(path);
}
#endif

void QWoSftpWidget::onRemoteHomeButtonClicked()
{
    onRemoteMenuGoHomeDirectory();
}

void QWoSftpWidget::onRemoteBackButtonClicked()
{
    onRemoteMenuReturnTopDirectory();
}

void QWoSftpWidget::onRemoteForwardButtonClicked()
{
    const QModelIndex& idx = m_remote->currentIndex();
    if(!idx.isValid()) {
        QKxMessageBox::message(this, tr("SFTP"), tr("No items are currently selected."), false);
        return;
    }
    onRemoteItemDoubleClicked(idx);
}

void QWoSftpWidget::onRemoteReloadButtonClicked()
{
    onRemoteMenuReloadDirectory();
}

void QWoSftpWidget::onRemoteLocateSshButtonClicked()
{
    locateSshCurrentPath(false);
}

void QWoSftpWidget::onRemoteFollowButtonClicked()
{
    QWoMainWindow *mw = QWoMainWindow::instance();
    QVariant v = ui->btnFollow->property(SYNC_FOLLOW_FLAG);
    if(v.toBool()) {
        ui->btnFollow->setProperty(SYNC_FOLLOW_FLAG, false);
        ui->btnFollow->setIcon(QIcon("../private/skins/black/select2.png"));
        ui->btnFollow->setToolTip(tr("The directory is out of sync with the terminal."));
        if(mw) {
            mw->showTemporaryStatus(tr("SFTP directory auto-sync disabled"), 2000);
        }
    }else{
        ui->btnFollow->setProperty(SYNC_FOLLOW_FLAG, true);
        ui->btnFollow->setIcon(QIcon("../private/skins/black/select4.png"));
        ui->btnFollow->setToolTip(tr("Keep the directory synchronized with the terminal."));
        if(!locateSshCurrentPath(true) && mw) {
            mw->showTemporaryStatus(tr("SFTP auto-sync enabled; waiting for SSH directory update..."), 2500);
        }
    }
}

void QWoSftpWidget::onRemoteTransferButtonClicked()
{
    m_transfer->setVisible(!m_transfer->isVisible());
}

void QWoSftpWidget::onRemoteEditorsButtonClicked()
{
    QStringList files = m_fileWatcher->files();

    QWoSftpEditorDialog dlg(files, this);
    QObject::connect(&dlg, SIGNAL(stopArrived(QString)), this, SLOT(onFileWatchStopArrived(QString)));
    QObject::connect(&dlg, &QWoSftpEditorDialog::clearAll, this, [=](){
       cleanupEditorsOrFilesWatch();
    });
    QObject::connect(&dlg, &QWoSftpEditorDialog::ftpSettingArrived, this, [=](){
       QMetaObject::invokeMethod(QWoMainWindow::instance(), "onActionFtpOptionsTriggered", Qt::QueuedConnection);
    });
    dlg.exec();
}

void QWoSftpWidget::onRemotePathChanged(const QString &path)
{
    ui->remotePath->setText(path);
    QWoSetting::setValue(QString("sftp/lastPathRemote:%1").arg(m_target), path);
}

void QWoSftpWidget::onRemoteDropArrived(const QList<QUrl> &urls)
{
    const QList<QFileInfo> infos = SftpUploadPolicy::collectDropFileInfos(urls);
    QStringList tasks;
    tasks.reserve(infos.size());
    for(const QFileInfo &fi : infos) {
        tasks.append(fi.absoluteFilePath());
    }
    if(!tasks.isEmpty()) {
        QMetaObject::invokeMethod(this, "runUploadTask", Qt::QueuedConnection, Q_ARG(QStringList, tasks));
    }
}

void QWoSftpWidget::onLocalHomeButtonClicked()
{
    m_localModel->setHome();
}

void QWoSftpWidget::onLocalBackButtonClicked()
{
    QString path = m_localModel->path();
    if(path.isEmpty()) {
        return;
    }
    QFileInfo fi(path);
    if(fi.isRoot()) {
        m_localModel->setHome();
    }else {
        QString path = fi.absolutePath();
        m_localModel->setPath(path);
    }
}

void QWoSftpWidget::onLocalForwardButtonClicked()
{
    const QModelIndex& idx = m_local->currentIndex();
    if(!idx.isValid()) {
        QKxMessageBox::message(this, tr("SFTP"), tr("No items are currently selected."), false);
        return;
    }
    QFileInfo fi = m_localModel->fileInfo(idx);
    if(fi.isDir()) {
        QString path = fi.absoluteFilePath();
        m_localModel->setPath(path);
    }
}

void QWoSftpWidget::onLocalReloadButtonClicked()
{
    m_localModel->reload();
}

void QWoSftpWidget::onLocalBrowserButtonClicked()
{
    QString path = ui->localPath->text();
    if(!QDesktopServices::openUrl(QUrl::fromLocalFile(path))){
        QKxMessageBox::information(this, tr("Open file"), tr("Failed to open:")+path);
    }
}

void QWoSftpWidget::onLocalPathChanged(const QString &path)
{
    ui->localPath->setText(path);
    QWoSetting::setValue("sftp/lastPathLocal", path);
}

void QWoSftpWidget::onLocalDropArrived(const QList<QUrl> &urls)
{
    for(auto it = urls.begin(); it != urls.end(); it++) {
        const QUrl& url = *it;
        QString localFile = url.toLocalFile();
        QFileInfo fi(localFile);
        if(fi.exists()) {
            if(fi.isDir()) {
                m_localModel->setPath(fi.absoluteFilePath());
            }else{
                m_localModel->setPath(fi.path());
            }
            return;
        }
    }
}


void QWoSftpWidget::onWatchFileChanged(const QString& _file)
{
    const QString& file = QDir::cleanPath(_file);
    if(m_filesWatch.contains(file)) {
        QFileInfo fi(file);
        if(!m_fileWatcher->addPath(file)) {
            qInfo() << "failed to watch file" << file;
        }
        FileWatchActive act = m_filesWatch.value(file);
        if(act.lastModified != fi.lastModified()) {
            QDateTime lastModified = act.lastModified;
            act.lastModified = fi.lastModified();
            m_filesWatch.insert(file, act);
            QMetaObject::invokeMethod(this, "handleEditCommit", Qt::QueuedConnection, Q_ARG(QString, act.fileSave), Q_ARG(QString, act.fileRemote), Q_ARG(qint64, lastModified.toMSecsSinceEpoch()));
        }
    }
}

void QWoSftpWidget::onFileWatchStopArrived(const QString &_file)
{
    const QString& file = QDir::cleanPath(_file);
    m_fileWatcher->removePath(file);
    m_filesWatch.remove(file);
}

void QWoSftpWidget::onTransferCommandStart(int type, const QVariantMap& userData)
{
    Q_UNUSED(type);
    Q_UNUSED(userData);
    resetTransferGeometry();
    if(!m_transfer->isVisible()) {
        QTimer::singleShot(0, this, SLOT(onTransferAdjustSize()));
    }
    m_transfer->show();
    m_transfer->raise();
}

/*
#define MT_FTP_OPENDIR      (10)
#define MT_FTP_MKDIR        (11)
#define MT_FTP_RMDIR        (12)
#define MT_FTP_UNLINK       (13)
#define MT_FTP_DOWNLOAD     (14)
#define MT_FTP_UPLOAD       (15)
#define MT_FTP_UPLOADNEXT   (16)
#define MT_FTP_ABORT        (17)
#define MT_FTP_LISTFILE     (18)
#define MT_FTP_LISTFILENEXT (19)
*/

void QWoSftpWidget::onTransferCommandFinish(int type, const QVariantMap& userData)
{
    if(type == 14) {
        // MT_FTP_DOWNLOAD
        if(m_localModel) {
            m_localModel->reload();
        }
    }else if(type == 11 || type == 12 || type == 13 || type == 15){
        // MT_FTP_UPLOAD
        onRemoteMenuReloadDirectory();
    }
}

void QWoSftpWidget::onTransferAdjustSize()
{
    if(m_transfer) {
        m_transfer->setFixedWidth(transferPreferWidth());
        m_transfer->adjustSize();
        resetTransferGeometry();
    }
}

void QWoSftpWidget::onCommandStart(int t, const QVariantMap& userData)
{
    if(t == MT_FTP_STAT_FILES) {
        return;
    }
    m_loading->show();
}

/*
 * qwossh.h
#define MT_FTP_OPENDIR      (10)
#define MT_FTP_MKDIR        (11)
#define MT_FTP_RMDIR        (12)
#define MT_FTP_UNLINK       (13)
*/
void QWoSftpWidget::onCommandFinish(int t, const QVariantMap& userData)
{
    m_loading->hide();
    QString reason = userData.value("reason").toString();
    if(t == MT_FTP_WRITE_FILE_CONTENT) {
        onRemoteMenuReloadDirectory();
    }else if(t == MT_FTP_CHMOD) {
        onRemoteMenuReloadDirectory();
    }else if(t == MT_FTP_RENAME) {
        onRemoteMenuReloadDirectory();
    }else if(t == MT_FTP_DOWNLOAD) {
        QString command = userData.value("command").toString();
        if(command == "editFile"){
            QString fileSave = userData.value("local").toString();
            QString fileRemote = userData.value("remote").toString();
            if(reason == "ok") {
                QMetaObject::invokeMethod(this, "handleEdit", Qt::QueuedConnection, Q_ARG(QString,fileSave), Q_ARG(QString,fileRemote));
                return;
            }
            QString errorString = userData.value("errorString").toString();
            QString msg = tr("Failed to edit the file: %1, for reason: %2").arg(fileRemote).arg(errorString);
            bool bubbleSync = userData.value("bubbleSync", false).toBool();
            if(bubbleSync) {
                bubbleSyncGet()->setMessage(tr("File synchronization"), msg);
            }else{
                QKxMessageBox::message(this, tr("File information"), msg);
            }
            return;
        }else if(command == "viewFile") {
            QString fileSave = userData.value("local").toString();
            QString fileRemote = userData.value("remote").toString();
            if(reason == "ok") {
                QMetaObject::invokeMethod(this, "handleView", Qt::QueuedConnection, Q_ARG(QString,fileSave), Q_ARG(QString,fileRemote));
                return;
            }
            QString errorString = userData.value("errorString").toString();
            QString msg = tr("Failed to view the file: %1, for reason: %2").arg(fileRemote).arg(errorString);
            bool bubbleSync = userData.value("bubbleSync", false).toBool();
            if(bubbleSync) {
                bubbleSyncGet()->setMessage(tr("File synchronization"), msg);
            }else{
                QKxMessageBox::message(this, tr("File information"), msg);
            }
            return;
        }
    }else if(t == MT_FTP_UPLOAD) {
        QString command = userData.value("command").toString();
        if(command == "editFile"){
            QString fileSave = userData.value("local").toString();
            QString fileRemote = userData.value("remote").toString();
            QString errorString = userData.value("errorString").toString();
            QString msg = tr("Successfully submitted the modified file: %1").arg(fileRemote);
            if(reason != "ok") {
                msg = tr("Failed to submit the modified file: %1").arg(fileRemote);
                msg += tr(", for reason: %1").arg(errorString);
            }

            bool bubbleSync = userData.value("bubbleSync", false).toBool();
            if(bubbleSync) {
                bubbleSyncGet()->setMessage(tr("File synchronization"), msg);
            }else{
                QKxMessageBox::message(this, tr("File information"), msg);
            }
            return;
        }
    }else if(t == MT_FTP_STAT_FILES) {
        const int checkId = userData.value("uploadCheckId", 0).toInt();
        if(!m_pendingUploads.contains(checkId)) {
            return;
        }
        PendingUploadBatch batch = m_pendingUploads.take(checkId);
        if(reason == "fatal") {
            release();
            showPanelMessage(QMessageBox::Warning, tr("Upload paused"),
                             tr("Failed to check existing remote files because the SFTP connection was lost. Upload cancelled to prevent accidental overwrite."));
            return;
        }
        if(reason == "abort") {
            return;
        }
        if(reason != "ok") {
            const QString errStr = userData.value("errorString").toString();
            const QString failedFile = userData.value("failedFile").toString();
            QString msg = tr("Failed to verify whether target files already exist on the server. Upload was paused to avoid silent overwrite.");
            if(!failedFile.isEmpty()) {
                msg += QStringLiteral("\n") + tr("File: %1").arg(failedFile);
            }
            if(!errStr.isEmpty()) {
                msg += QStringLiteral("\n") + tr("Reason: %1").arg(errStr);
            }
            showPanelMessage(QMessageBox::Warning, tr("Upload paused"), msg);
            return;
        }
        QHash<QString, SftpRemoteEntry> remoteEntries;
        const QVariantMap existingMap = userData.value("existingFiles").toMap();
        for(auto it = existingMap.constBegin(); it != existingMap.constEnd(); ++it) {
            const QVariantMap info = it.value().toMap();
            const QString typeStr = info.value("type").toString();
            SftpRemoteEntry entry;
            entry.exists = true;
            entry.isDir = (typeStr == QStringLiteral("d"));
            entry.isLink = (typeStr == QStringLiteral("l"));
            entry.size = info.value("size").toLongLong();
            const qint64 mtime = info.value("mtime").toLongLong();
            if(mtime > 0) {
                entry.modified = QDateTime::fromSecsSinceEpoch(mtime);
            }
            remoteEntries.insert(it.key(), entry);
        }
        finishUploadCheck(batch, remoteEntries);
        return;
    }else if(t == MT_FTP_FILE_INFO) {
        bool customEnter = userData.value("customEnter").toBool();
        if(customEnter) {            
            QVariantMap dm = userData.value("fileInfo").toMap();
            if(dm.isEmpty()) {
                static bool showBox = false;
                if(showBox) {
                    return;
                }
                showBox = true;
                QString path = userData.value("path").toString();
                QKxMessageBox::message(this, tr("File information"), tr("The remote path[%1] does not exist or does not have permission to access it?").arg(path));
                showBox = false;
                return;
            }
            if(!m_sftp) {
                return;
            }
            QString path = dm.value("absPath").toString();
            QString name = dm.value("name").toString();
            QString type = dm.value("type").toString();
            if(type.isEmpty() || type.at(0) != "d") {
                sftpGet()->openDir(path);
            }else{
                sftpGet()->openDir(path + "/" + name);
            }
            return;
        }
    }
    if(reason == "fatal") {
        release();
    }else if(reason == "error") {
        QString err = userData.value("errorString").toString();
        if(!err.isEmpty()) {
            if(t == MT_FTP_CHMOD) {
                err += "\r\n";
                err += tr("Chmod");
                err += "\r\n";
                QString path = userData.value("path").toString();
                err += path;
            }else if(t == MT_FTP_RENAME){
                err += "\r\n";
                err += tr("Rename");
                err += "\r\n";
                QString pathOld = userData.value("pathOld").toString();
                QString pathNew = userData.value("pathNew").toString();
                err += "\r\n";
                err += pathOld;
                err += "\r\n";
                err += pathNew;
            }
            QKxMessageBox::message(this, tr("Error"), err);
        }
    }
    if(t == 11 || t == 12 || t == 13) {
        onRemoteMenuReloadDirectory();
    }
}
