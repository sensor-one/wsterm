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

#include "qwossh.h"
#include "qwosshconf.h"
#include "qwosftpuploadpolicy.h"
#include "qwosftptransferpolicy.h"
#include "qkxver.h"
#include "qwoutils.h"
#include "qwosetting.h"
#include "qwoidentify.h"
#include "qwolocalsshagent.h"

#include <qssh.h>
#include <libssh/libssh.h>
#include <libssh/server.h>
#include <libssh/sftp.h>

#include <QEventLoop>
#include <QDebug>
#include <QDataStream>
#include <QWaitCondition>
#include <QCoreApplication>
#include <QDateTime>
#include <QFile>
#include <QDir>
#include <QMutex>
#include <QBuffer>
#include <QAtomicInt>
#include <QUrl>
#include <QMap>
#include <QSet>
#include <QTimer>
#include <QElapsedTimer>
#include <vector>

#ifdef Q_OS_WIN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <fcntl.h>
#define myclosesocket  closesocket

#else
#include <netdb.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <errno.h>
#define myclosesocket(x)    close(x)
#endif

#define MAX_CHANNEL      (100)
#define MAX_BUFFER       (1024*70)
#define SFTP_WRITE_CHUNK (1024*32)

#define FTP_TYPE_OPENDIR    (1)

static ulong LOCAL_IP = inet_addr("127.0.0.1");


static int connectToAgent(const QByteArray& host, int port) {
    struct addrinfo *ai = nullptr;
    struct addrinfo *itr = nullptr;

    int err = QWoUtils::getAddrInfos(host, port, &ai);
    if(err != 0) {
        return -1;
    }
    int sockFd = -1;
    for (itr = ai; itr != nullptr; itr = itr->ai_next) {
        /* create socket */
        socket_t fd = socket(itr->ai_family, itr->ai_socktype, itr->ai_protocol);
        err = ::connect(fd, itr->ai_addr, itr->ai_addrlen);
        if(err != 0){
            myclosesocket(fd);
            continue;
        }
        sockFd = fd;
        break;
    }
    QWoUtils::freeAddrInfos(ai);
    return sockFd;
}

static int handleAuthenticateByInternalKeys(ssh_session session, int method) {
    if(method & SSH_AUTH_METHOD_PUBLICKEY) {
        // inner
        QMap<QString, IdentifyInfo> all = QWoIdentify::loadFromSqlite();
        for(auto it = all.begin(); it != all.end(); it++) {
            QString name = it.key();
            IdentifyInfo ti = it.value();
            QByteArray prvKey = ti.prvKey;
            ssh_key key = nullptr;
            int err = ssh_pki_import_privkey_base64(prvKey.data(), nullptr, nullptr, nullptr, &key);
            if(err == SSH_OK) {
                err = ssh_userauth_publickey(session, nullptr, key);
                ssh_key_free(key);
                if(err == SSH_AUTH_SUCCESS) {
                    return 1;
                }
            }
        }
    }
    return 0;
}

static int handleAuthenticateByDotSshPath(ssh_session session, int method) {
    if(method & SSH_AUTH_METHOD_PUBLICKEY) {
        if(QKxVer::instance()->isFullFeather() && QWoSetting::enableUserHomeIdentityFiles()) {
            QString path = QDir::cleanPath(QDir::homePath() + "/.ssh");
            QDir d(path);
            QFileInfoList fis = d.entryInfoList(QDir::Files);
            for(auto it = fis.begin(); it != fis.end(); it++) {
                QFileInfo fi = *it;
                QString fileName = fi.fileName();
                if(fileName.endsWith(".pub")) {
                    continue;
                }
                QFile f(fi.absoluteFilePath());
                if(!f.open(QFile::ReadOnly)) {
                    continue;
                }
                QByteArray prvKey = f.readAll();
                f.close();
                ssh_key key = nullptr;
                int err = ssh_pki_import_privkey_base64(prvKey.data(), nullptr, nullptr, nullptr, &key);
                if(err == SSH_OK) {
                    err = ssh_userauth_publickey(session, nullptr, key);
                    ssh_key_free(key);
                    if(err == SSH_AUTH_SUCCESS) {
                        return 1;
                    }
                }
            }
        }
    }

    return 0;
}

static int handleAuthenticateBySshAgent(ssh_session session, int method) {
    if(method & SSH_AUTH_METHOD_PUBLICKEY) {
        if(QKxVer::instance()->isFullFeather() && QWoSetting::enableLocalSshAgent()) {
            QString addr = QWoSetting::lastLocalSshAgentAddress();
            if(addr.isEmpty()) {
                addr = QWoSetting::sshAuthSockDefault();
            }
            if(!addr.isEmpty()) {
                if(addr.startsWith(QLatin1Char('/'))) {
                    ssh_options_set(session, SSH_OPTIONS_IDENTITY_AGENT, addr.toLatin1());
                    int err = ssh_userauth_agent(session, nullptr);
                    if(err == SSH_AUTH_SUCCESS) {
                        return 1;
                    }
                }else{
                    QString host = QWoLocalSshAgentServer::instance()->host();
                    int port = QWoLocalSshAgentServer::instance()->port();
                    int fd = connectToAgent(host.toUtf8(), port);
                    if(fd >= 0) {
                        ssh_set_agent_socket(session, fd);
                        int err = ssh_userauth_agent(session, nullptr);
                        myclosesocket(fd);
                        if(err == SSH_AUTH_SUCCESS) {
                            return 1;
                        }
                    }
                }
            }
        }

        if(QKxVer::instance()->isFullFeather() && QWoSetting::enableRemoteSshAgent()) {
            QString addr = QWoSetting::remoteSshAgentAddress();
            QStringList hp = addr.split(':');
            if(hp.size() != 2) {
                return 0;
            }

            QByteArray host = hp.at(0).toUtf8();
            int port = hp.at(1).toInt();
            int fd = connectToAgent(host, port);
            if(fd < 0) {
                return 0;
            }
            ssh_set_agent_socket(session, fd);
            int err = ssh_userauth_agent(session, nullptr);
            myclosesocket(fd);
            if(err == SSH_AUTH_SUCCESS) {
                return 1;
            }
        }
    }

    return 0;
}

class QSshInteractiveClient : public QSshAuthClient
{
public:
    explicit QSshInteractiveClient(const TargetInfo& ti, QObject *parent)
        : QSshAuthClient(ti, parent){

    }

    virtual bool open() = 0;
private:
    int authenticateThirdparty(ssh_session session, int method) {
        int err = 0;
        err = handleAuthenticateByInternalKeys(session, method);
        if(err != 0) {
            return err;
        }
        if(!QKxVer::instance()->isFullFeather() || !QWoSetting::allowToUseExternalIdentityFiles()) {
            return 0;
        }
        err = handleAuthenticateByDotSshPath(session, method);
        if(err != 0) {
            return err;
        }
        err = handleAuthenticateBySshAgent(session, method);
        if(err != 0) {
            return err;
        }
        return 0;
    }
};

class QPowerProxyClient : public QSshProxyClient {
public:
    explicit QPowerProxyClient(const TargetInfo& ti, QObject* parent)
        : QSshProxyClient(ti, parent){

    }

private:
    int authenticateThirdparty(ssh_session session, int method) {
        int err = 0;
        err = handleAuthenticateByInternalKeys(session, method);
        if(err != 0) {
            return err;
        }
        if(!QKxVer::instance()->isFullFeather() || !QWoSetting::allowToUseExternalIdentityFiles()) {
            return 0;
        }
        err = handleAuthenticateByDotSshPath(session, method);
        if(err != 0) {
            return err;
        }
        err = handleAuthenticateBySshAgent(session, method);
        if(err != 0) {
            return err;
        }
        return 0;
    }
};

class QWoPowerShell : public QWoSshShell
{
private:
    ssh_channel m_channel;
    int m_colsLast, m_rowsLast;
    bool m_cmd;
public:
    QWoPowerShell(bool cmd, QObject *parent)
        : QWoSshShell(parent)
        , m_channel(nullptr)
        , m_colsLast(80)
        , m_rowsLast(24)
        , m_cmd(cmd) {

    }

    virtual ~QWoPowerShell() {
        if(m_channel) {
            ssh_channel_close(m_channel);
            ssh_channel_free(m_channel);
            m_channel = nullptr;
        }
    }

    void* channel() {
        return m_channel;
    }
public:
    bool _handleOpen(void *session) {
        m_channel = ssh_channel_new(ssh_session(session));
        if (m_channel == nullptr){
            return false;
        }
        ssh_channel_set_blocking(m_channel, 1);
        if (ssh_channel_open_session(m_channel) != SSH_OK) {
            return false;
        }
        const QByteArray term = m_termType.isEmpty() ? QByteArray(DEFAULT_TERMINAL_TYPE) : m_termType;
        if(ssh_channel_request_pty_size(m_channel, term.constData(), m_colsLast, m_rowsLast) != SSH_OK) {
            return false;
        }
        if(!m_cmd){
            if(ssh_channel_request_shell(m_channel) != SSH_OK) {
                return false;
            }
        }
        return true;
    }

    bool handleOpen(void *session) {
        bool ok = _handleOpen(session);
        emit connectionFinished(ok);
        return ok;
    }

    void handleClose(int code) {
        if(!m_closeState.testAndSetOrdered(ChannelRunning, ChannelClosing)) {
            return;
        }
        // qDebug() << "handleClose" << "ssh_channel_get_exit_status" << m_lastCommandExitStatus;
        if(m_channel) {
            ssh_channel_close(m_channel);
            m_lastCommandExitStatus = ssh_channel_get_exit_status(m_channel);
            ssh_channel_free(m_channel);
            m_channel = nullptr;
        }
        // Keep m_closeState == ChannelClosing until the GUI thread runs onWorkerCloseCompleted()
        // so release() can NEVER delete this object while the worker thread is still executing inside handleClose().
        QMetaObject::invokeMethod(this, "onWorkerCloseCompleted", Qt::QueuedConnection, Q_ARG(int, code));
    }

    bool handleRead() {        
        int total = 0;
        while(1){
            QByteArray buf(MAX_BUFFER, Qt::Uninitialized);
            int nbytes = ssh_channel_read_nonblocking(m_channel, buf.data(), MAX_BUFFER, 0);
            if(nbytes == 0) {
                return true;
            }else if(nbytes < 0) {                
                return false;
            }
            total += nbytes;
            buf.resize(nbytes);
            emitSendData(buf);
        }
        return true;
    }

    bool handleRequest(MsgRequest &msg) {
        if(m_channel == nullptr) {
            return false;
        }
        if(msg.type == MT_PTYDATA) {
            if(m_cmd) {
                int err = ssh_channel_request_exec(m_channel, msg.data);
                return err != SSH_ERROR;
            }
            int err = ssh_channel_write(m_channel, msg.data.data(), msg.data.length());
            return err != SSH_ERROR;
        }else if(msg.type == MT_PTYSIZE) {
            int cols, rows;
            QDataStream buf(msg.data);
            buf >> cols >> rows;
            m_colsLast = cols;
            m_rowsLast = rows;
            int err = ssh_channel_change_pty_size(m_channel, cols, rows);
            return err != SSH_ERROR;
        }else if(msg.type == MT_SIGNAL) {
            QByteArray sig;
            QDataStream buf(msg.data);
            buf >> sig;
            int err = ssh_channel_request_send_signal(m_channel, sig);
            return err != SSH_ERROR;
        }else if(msg.type == MT_BREAK) {
            int length;
            QDataStream buf(msg.data);
            buf >> length;
            int err = ssh_channel_request_send_break(m_channel, length);
            return err != SSH_ERROR;
        }
        return true;
    }

    bool handleSize(int cols, int rows) {
        ssh_channel_change_pty_size(m_channel, cols, rows);
        return true;
    }

    bool handleWrite(const QByteArray& data) {
        int err = ssh_channel_write(m_channel, data.data(), data.length());
        return err == SSH_ERROR;
    }
};

class QWoPowerSftp : public QWoSshFtp
{
    ssh_channel m_channel;
    sftp_session m_sftp;

    enum EAsynOperation { eNone, eUpload, eDownload, eRmDir, eListFile, eChmodFile};
    EAsynOperation m_opAsync;
    QList<MsgRequest> m_asyncTasks;

    QVariantMap m_userData;

    QFile m_lfile;
    sftp_file m_rfile;
    qint64 m_total;
    int m_asyncRequest, m_percent, m_tickLast, m_speedPerSecond;
    qint64 m_speedBytes;
    QElapsedTimer m_progressTimer;
    QByteArray m_pathCurrent;
    QByteArray m_uploadFinalRemote;
    QByteArray m_uploadTempRemote;
    int m_uploadPolicy;
    uint32_t m_uploadPreserveMode;
    bool m_hasUploadPreserveMode;
    int m_activeUploadAbortGen;
    bool m_abort;
    // for list file next.
    QList<QByteArray> m_listFileNext;

    // for chmod folder next.
    struct ChmodFolderNext {
        QByteArray path; // path for folder.
        int permission;
    };

    QList<ChmodFolderNext> m_chmodFolderNext;
    // for rmDir
    QList<QVariantMap> m_rmDirNext;
    QString m_errorString;
public:
    explicit QWoPowerSftp(QObject *parent = nullptr)
     : QWoSshFtp(parent)
     , m_channel(nullptr)
     , m_sftp(nullptr)
     , m_opAsync(eNone)
     , m_rfile(nullptr)
     , m_total(0)
     , m_asyncRequest(0)
     , m_percent(0)
     , m_tickLast(0)
     , m_speedPerSecond(0)
     , m_speedBytes(0)
     , m_uploadPolicy(QWoSshFtp::TP_Override)
     , m_uploadPreserveMode(0)
     , m_hasUploadPreserveMode(false)
     , m_activeUploadAbortGen(0)
     , m_abort(false) {

    }
    virtual ~QWoPowerSftp() {
        if(m_rfile) {
            sftp_close(m_rfile);
        }
        if(m_sftp) {
            sftp_free(m_sftp);
        }
    }

    bool uploadNext(const QVariantMap& user) {
        if(m_conn) {
            m_conn->internalUploadNext(this, user);
        }
        return true;
    }

    bool listFileNext(const QVariantMap& user) {
        if(m_listFileNext.isEmpty()) {
            return false;
        }
        if(m_conn) {
            QByteArray path = m_listFileNext.takeFirst();
            m_conn->internalListFileNext(this, path, user);
            return true;
        }
        return false;
    }

    bool chmodFolderNext(const QVariantMap& user) {
        if(m_chmodFolderNext.isEmpty()) {
            return false;
        }
        if(m_conn) {
            ChmodFolderNext next = m_chmodFolderNext.takeFirst();
            m_conn->internalChmodFolderNext(this, next.path, next.permission, user);
            return true;
        }
        return false;
    }

    bool rmDirNext(const QVariantMap& user) {
        if(m_rmDirNext.isEmpty()) {
            return false;
        }
        if(m_conn) {
            QVariantMap next = m_rmDirNext.takeLast();
            QByteArray path = next.value("filePath").toByteArray();
            bool isDir = next.value("isDir").toBool();
            m_conn->internalRemoveFileNext(this, path, isDir, user);
            return true;
        }
        return false;
    }

    void runAyncTaskNext() {
        if(!m_asyncTasks.isEmpty()) {
            const MsgRequest& req = m_asyncTasks.takeFirst();
            m_conn->internalAsyncTaskNext(this, req.type, req.data);
        }
    }

private:
    inline bool isChannelStopping() const {
        return m_channelStopping.loadAcquire() != 0 || m_closeState.loadAcquire() != ChannelRunning;
    }

    inline bool isAborted() const {
        return m_abort || m_abortFlag.loadAcquire() != 0 || isChannelStopping();
    }

    inline bool isTaskAborted(int taskAbortGen) const {
        return m_abort || isChannelStopping()
            || (taskAbortGen >= 0 && m_abortGen.loadAcquire() != taskAbortGen);
    }

    inline QByteArray canonicalizePath(const QByteArray& _path) {
        QByteArray path = _path;
        if(path.startsWith('~')) {
            char *tmp = sftp_canonicalize_path(m_sftp, ".");
            if(tmp == nullptr) {
                return QByteArray();
            }
            path = path.mid(1);
            path.insert(0, tmp);
            ssh_string_free_char(tmp);
        }else if(!path.isEmpty() && !path.startsWith('/')) {
            char *tmp = sftp_canonicalize_path(m_sftp, ".");
            if(tmp != nullptr) {
                QByteArray cwd(tmp);
                ssh_string_free_char(tmp);
                if(!cwd.isEmpty()) {
                    path = (cwd == "/") ? ("/" + path) : (cwd + "/" + path);
                }
            }
        }
        return path;
    }

    void handleError(const QString& err, const QVariantMap& userData) {
        m_errorString = err;
        emit errorArrived(err, userData);
    }

    void handleCommandStart(int type, const QVariantMap& user) {
        emit commandStart(type, user);
    }

    void handleCommandFinish(int type, const QVariantMap& user) {
        emit commandFinish(type, user);
        runAyncTaskNext();
    }

    QVariantMap mkDirResult(int err, const QVariantMap& user) {
        QVariantMap dm = user;
        if(err == -999) {
            dm.insert("reason", "abort");
        }else if(err < 0) {
            int code = sftpLastError(dm);
            if(code == SSH_FX_FILE_ALREADY_EXISTS) {
                dm.insert("reason", "ok");
            }else if(code == 0 || code == SSH_FX_NO_CONNECTION || code == SSH_FX_CONNECTION_LOST) {
                // net broken, will has code == 0. so add it.
                dm.insert("reason", "fatal");
            }else{
                dm.insert("reason", "error");
            }
        }else{
            dm.insert("reason", "ok");
        }
        return dm;
    }

    bool channelValid() {
        ssh_channel rchn = ssh_channel(m_sftp->channel);
        return !(ssh_channel_is_eof(rchn) || ssh_channel_is_closed(rchn));
    }

    QVariantMap reasonResult(int err, const QVariantMap& user) {
        QVariantMap dm = user;
        if(err == -999) {
            dm.insert("code", -999);
            dm.insert("reason", "abort");
        }else if(err < 0) {
            int code = sftpLastError(dm);
            dm.insert("code", code);
            qDebug() << "reasonResult" << err << code << user;
            if(dm.value("errorString").toString().isEmpty()) {
                if(m_sftp && m_sftp->session) {
                    const QString sshErr = SftpUploadPolicy::sanitizeSshFallbackError(
                        QString::fromUtf8(ssh_get_error(m_sftp->session)));
                    if(!sshErr.isEmpty()) {
                        dm.insert("errorString", sshErr);
                    }
                }
                if(dm.value("errorString").toString().isEmpty()) {
                    dm.insert("errorString", tr("SFTP operation failed (code %1)").arg(err));
                }
            }
            if(code == 0) {
                if(channelValid()) {
                    dm.insert("reason", "error");
                }else{
                    dm.insert("reason", "fatal");
                }
            }else if(code == SSH_FX_NO_CONNECTION || code == SSH_FX_CONNECTION_LOST) {
                // net broken, will has code == 0. so add it.                
                dm.insert("reason", "fatal");
            }else{
                dm.insert("reason", "error");
            }
        }else{
            dm.insert("code", 0);
            dm.insert("reason", "ok");
        }
        return dm;
    }

    /**
     * It cannot be fully trusted. In some cases, it returns an error code of 0 even though the network is disconnected
     */
    bool isFtpFatal() {
        int code = sftp_get_error(m_sftp);
        if(code == SSH_FX_NO_CONNECTION || code == SSH_FX_CONNECTION_LOST) {
            return true;
        }
        return false;
    }

    int sftpLastError(QVariantMap& dm) {
        int code = sftp_get_error(m_sftp);
        if(!dm.value("errorString").toString().isEmpty()) {
            // Preserve detailed error strings (e.g., rollback backup path or overwrite protection reason).
            return code;
        }
        switch (code) {
        case SSH_FX_FILE_ALREADY_EXISTS:
            dm.insert("errorString", tr("The file is already exist"));
            break;
        case SSH_FX_NO_SUCH_FILE:
        case SSH_FX_NO_SUCH_PATH:
            dm.insert("errorString", tr("No such file or directory path exists"));
            break;
        case SSH_FX_PERMISSION_DENIED:
            dm.insert("errorString", tr("Permission denied"));
            break;
        case SSH_FX_FAILURE:
            dm.insert("errorString", tr("Generic failure"));
            break;
        case SSH_FX_BAD_MESSAGE:
            dm.insert("errorString", tr("Garbage received from server"));
            break;
        case SSH_FX_NO_CONNECTION:
            dm.insert("errorString", tr("No connection has been set up"));
            break;
        case SSH_FX_CONNECTION_LOST:
            dm.insert("errorString", tr("There was a connection, but we lost it"));
            break;
        case SSH_FX_OP_UNSUPPORTED:
            dm.insert("errorString", tr("Operation not supported by the server"));
            break;
        case SSH_FX_INVALID_HANDLE:
            dm.insert("errorString", tr("Invalid file handle"));
            break;
        case SSH_FX_WRITE_PROTECT:
            dm.insert("errorString", tr("We are trying to write on a write-protected filesystem"));
            break;
        case SSH_FX_NO_MEDIA:
            dm.insert("errorString", tr("No media in remote drive"));
            break;
        }
        return code;
    }

    int runListFile(const QByteArray& path, const QVariantMap& user) {
        m_abort = false;
        m_userData = user;
        m_errorString.clear();
        handleCommandStart(MT_FTP_LISTFILE, user);
        m_listFileNext.clear();
        m_opAsync = eListFile;
        int code = _runListFile(path, m_userData);
        if(code <= 0) {
            m_opAsync = eNone;
            m_listFileNext.clear();
            handleCommandFinish(MT_FTP_LISTFILE, reasonResult(code, m_userData));
        }
        return code;
    }

    int _runListFile(const QByteArray& _path, QVariantMap& user) {
        QByteArray path = canonicalizePath(_path);
        if(path.isEmpty()) {
            return -1;
        }
        sftp_dir dir = sftp_opendir(m_sftp, path);
        if(dir == nullptr) {
            return -2;
        }
        QByteArray basePath = user.value("basePath").toByteArray();
        sftp_attributes attr;
        QList<QVariant> files;
        while ((attr = sftp_readdir(m_sftp, dir)) != nullptr && !m_abort){
            QByteArray name = attr->name;
            if(name.isEmpty() || name == "." || name == ".."
               || name.contains('/') || name.contains('\\') || name.contains('\0')) {
                sftp_attributes_free(attr);
                continue;
            }
            if(attr->type == 2) {
                m_listFileNext.append(path + "/" + name);
            }else{
                QVariantMap v;
                QByteArray filePath = path + "/" + name;
                filePath = filePath.replace(0, basePath.length(), "./");
                v.insert("filePath", filePath);
                v.insert("fileSize", qint64(attr->size));
                files.append(v);
            }
            sftp_attributes_free(attr);
        }
        emit fileList(files, user);
        if (sftp_closedir(dir) != SSH_NO_ERROR) {
            return -3;
        }
        if(m_abort) {
            return -999;
        }
        return listFileNext(user) ? 1 : 0;
    }

    int runOpenDir(const QStringList &paths, const QVariantMap& user) {
        m_abort = false;
        m_userData = user;
        m_errorString.clear();
        handleCommandStart(MT_FTP_OPENDIR, user);
        int code = 0;
        for(int i = 0; i < paths.length(); i++) {
            QString path = paths.at(i);
            QVariantMap dm = user;
            dm.insert("path", path);
            code = _runOpenDir(path.toUtf8(), dm);
            if(code == 0) {
                break;
            }
        }
        handleCommandFinish(MT_FTP_OPENDIR, reasonResult(code, m_userData));
        return code;
    }

    int _runOpenDir(const QByteArray& _path, QVariantMap& user) {
        QByteArray path = canonicalizePath(_path);
        if(path.isEmpty()) {
            return -1;
        }
        sftp_dir dir = sftp_opendir(m_sftp, path);
        if(dir == nullptr) {
            return -2;
        }
        sftp_attributes attr;
        QList<QList<QByteArray>> all;
        int ownerMax = 0, groupMax = 0, sizeMax = 0, dateMax = 0, nameMax = 0;
        while ((attr = sftp_readdir(m_sftp, dir)) != nullptr && !m_abort){
            QByteArray longName(attr->longname);
            QByteArray type = filePermissionToText(attr->type, attr->permissions);
            QByteArray owner(attr->owner);
            QByteArray group(attr->group);
            QByteArray size(QByteArray::number(qint64(attr->size)));
            qint64 mtime = qMax(qint64(attr->mtime), qint64(attr->mtime64));
            if(mtime < 10) {
                mtime = qMax(qint64(attr->atime), qint64(attr->atime64));
            }
            QByteArray date = QByteArray::number(mtime);
            //QDateTime dt = QDateTime::fromMSecsSinceEpoch(mtime * 1000);
            //QByteArray date = dt.toString("dd.MM.yyyy hh:mm:ss").toLatin1();
            QByteArray name(attr->name);
            if(ownerMax < owner.length()) {
                ownerMax = owner.length();
            }
            if(groupMax < group.length()) {
                groupMax = group.length();
            }
            if(sizeMax < size.length()) {
                sizeMax = size.length();
            }
            if(dateMax < date.length()) {
                dateMax = date.length();
            }
            if(nameMax < name.length()) {
                nameMax = name.length();
            }
            QList<QByteArray> item;
            item.append(longName);
            item.append(type);
            item.append(owner);
            item.append(group);
            item.append(size);
            item.append(date);
            item.append(name);
            all.append(item);
            sftp_attributes_free(attr);
        }
        QList<QVariant> vall;
        for(int i = 0; i < all.length(); i++) {
            const QList<QByteArray> &item = all.at(i);
            QVariantMap mdata;
            QByteArray longName = item.at(0);
            mdata.insert("longName", item.at(0));
            QString label = item.at(1);
            mdata.insert("type", QString("%1").arg(label.at(0)));
            mdata.insert("permission", label);
            {
                QByteArray owner = item.at(2);
                mdata.insert("owner", owner);
                int nleft = (ownerMax + 7) / 8 * 8 + 1 - owner.length();
                for(int i = 0; i < nleft; i++) {
                    owner.prepend(QChar::Space);
                }
                label.append(owner);
            }
            {
                QByteArray group = item.at(3);
                mdata.insert("group", group);
                int nleft = (groupMax + 7) / 8 * 8 + 1 - group.length();
                for(int i = 0; i < nleft; i++) {
                    group.prepend(QChar::Space);
                }
                label.append(group);
            }
            {
                QByteArray size = item.at(4);
                mdata.insert("size", size);
                int nleft = (sizeMax + 7) / 8 * 8 + 1 - size.length();
                for(int i = 0; i < nleft; i++) {
                    size.prepend(QChar::Space);
                }
                label.append(size);
            }
            {
                QByteArray date = item.at(5);
                mdata.insert("date", date);
                int nleft = (dateMax + 7) / 8 * 8 + 1 - date.length();
                for(int i = 0; i < nleft; i++) {
                    date.prepend(QChar::Space);
                }
                label.append(date);
            }
            {
                QByteArray name = item.at(6);
                mdata.insert("name", name);
                int nleft = (nameMax + 7) / 8 * 8 + 1 - name.length();
                for(int i = 0; i < nleft; i++) {
                    name.prepend(QChar::Space);
                }
                label.append(name);
            }
            mdata.insert("label", label);
            vall.append(mdata);
        }
        if (sftp_closedir(dir) != SSH_NO_ERROR) {
            return -3;
        }
        char *tmp = sftp_canonicalize_path(m_sftp, path);
        if(tmp == nullptr) {
            return -4;
        }
        const QByteArray absPath(tmp);
        ssh_string_free_char(tmp);
        QVariantMap dm = user;
        dm.insert("absPath", absPath);
        emit dirOpen(absPath, vall, dm);
        m_pathCurrent = absPath;
        return 0;
    }

    int runFileContent(const QByteArray& remote, qint64 offset, qint64 maxSize, const QVariantMap& user) {
        m_abort = false;
        m_userData = user;
        m_errorString.clear();
        handleCommandStart(MT_FTP_READ_FILE_CONTENT, user);
        int code = _runFileContent(remote, offset, maxSize, m_userData);
        if(code <= 0) {
            handleCommandFinish(MT_FTP_READ_FILE_CONTENT, reasonResult(code, m_userData));
        }
        return code;
    }

    int _runFileContent(const QByteArray& _path, qint64 offset, qint64 maxSize, QVariantMap& user) {
        QByteArray path = canonicalizePath(_path);
        if(path.isEmpty()) {
            return -1;
        }
        sftp_attributes attr = sftp_stat(m_sftp, path);
        if(attr == nullptr) {
            return -2;
        }
        qint64 total = attr->size;
        sftp_attributes_free(attr);
        sftp_file rf = sftp_open(m_sftp, path, O_RDONLY, 0);
        if(rf == nullptr) {
            return -4;
        }
        if(offset > total || offset < 0) {
            sftp_close(rf);
            return -5;
        }
        if(sftp_seek64(rf, offset) < 0) {
            sftp_close(rf);
            return -8;
        }
        QByteArray buf;
        if(maxSize > 0) {
            buf.resize(static_cast<int>(maxSize));
            int n = sftp_read(rf, buf.data(), maxSize);
            if(n < 0) {
                sftp_close(rf);
                return -9;
            }
            buf.resize(n);
        }
        sftp_close(rf);
        QVariantMap file;
        file.insert("content", buf);
        file.insert("fileSize", total);
        file.insert("offset", offset);
        user.insert("fileContent", file);
        return 0;
    }

    int runWriteFileContent(const QByteArray& remote, const QByteArray& content, const QVariantMap& user) {
        m_abort = false;
        m_userData = user;
        m_errorString.clear();
        handleCommandStart(MT_FTP_WRITE_FILE_CONTENT, user);
        int code = _runWriteFileContent(remote, content, m_userData);
        if(code <= 0) {
            handleCommandFinish(MT_FTP_WRITE_FILE_CONTENT, reasonResult(code, m_userData));
        }
        return code;
    }

    int _runWriteFileContent(const QByteArray& _path, const QByteArray& content, QVariantMap& user) {
        QByteArray path = canonicalizePath(_path);
        if(path.isEmpty()) {
            return -1;
        }
        int access_type = O_WRONLY | O_CREAT | O_TRUNC;
        sftp_file wf = sftp_open(m_sftp, path, access_type, 0600);
        if(wf == nullptr) {
            return -1;
        }
        if(sftp_write(wf, content.data(), content.length()) != content.length()) {
            sftp_close(wf);
            return -2;
        }
        sftp_close(wf);
        return 0;
    }

    int runDownload(const QByteArray& remote, const QByteArray& local, int policy, const QVariantMap& user) {
        m_abort = false;
        m_userData = user;
        m_errorString.clear();
        handleCommandStart(MT_FTP_DOWNLOAD, user);
        emit progress(MT_FTP_DOWNLOAD, 0, user);
        m_opAsync = eDownload;
        const int code = _runDownload(remote, local, policy);
        if(code <= 0) {
            finishDownload(code);
        }
        return code;
    }

    void finishDownload(int code) {
        m_opAsync = eNone;
        // Snapshot the original SFTP status before close can reset it.
        QVariantMap result;
        if(code < 0) {
            result = reasonResult(code, m_userData);
        }
        if(m_rfile) {
            const int closeStatus = sftp_close(m_rfile);
            m_rfile = nullptr;
            if(code == 0 && closeStatus != SSH_NO_ERROR) {
                code = -3;
                result = reasonResult(code, m_userData);
            }
        }
        if(code == 0 && !m_lfile.flush()) {
            m_userData.insert("errorString", m_lfile.errorString());
            code = -10;
        }
        if(code == 0 && !SftpUploadPolicy::downloadSizeMatches(m_lfile.size(), m_total)) {
            const QString message = QCoreApplication::translate("QWoPowerSftp",
                "Download size mismatch. Expected %1 bytes, received %2.");
            m_userData.insert("errorString", message.arg(m_total).arg(m_lfile.size()));
            code = -11;
        }
        const qint64 finalSize = m_lfile.size();
        m_lfile.close();
        if(code == 0) {
            m_userData.insert("transferred", finalSize);
            m_userData.insert("total", m_total >= 0 ? m_total : finalSize);
            emit progress(MT_FTP_DOWNLOAD, 100, m_userData);
        }
        handleCommandFinish(MT_FTP_DOWNLOAD, result.isEmpty() ? reasonResult(code, m_userData) : result);
    }

    int _runDownload(const QByteArray& _remote, const QByteArray& local, int policy) {
        const QByteArray remote = canonicalizePath(_remote);
        if(remote.isEmpty()) {
            return -1;
        }
        sftp_attributes attr = sftp_stat(m_sftp, remote);
        if(attr == nullptr) {
            return -2;
        }
        m_total = (attr->flags & SSH_FILEXFER_ATTR_SIZE) ? qint64(attr->size) : -1;
        sftp_attributes_free(attr);
        m_rfile = sftp_open(m_sftp, remote, O_RDONLY, 0);
        if(!m_rfile) {
            return -4;
        }
        const QString filePath = QDir::cleanPath(QString::fromUtf8(local));
        QDir().mkpath(QFileInfo(filePath).absolutePath());
        m_lfile.setFileName(filePath);
        const bool resume = policy == QWoSshFtp::TP_Append;
        if(!SftpTransferPolicy::openDownloadTarget(m_lfile, policy)) {
            m_userData.insert("errorString", m_lfile.errorString());
            return -6;
        }
        const qint64 seekOffset = resume ? m_lfile.size() : 0;
        m_percent = (m_total > 0) ? SftpUploadPolicy::downloadProgress(seekOffset, m_total) : 0;
        m_speedPerSecond = 0;
        m_speedBytes = 0;
        m_tickLast = QDateTime::currentSecsSinceEpoch();
        m_progressTimer.start();
        m_userData.insert("transferred", seekOffset);
        m_userData.insert("total", m_total);
        m_userData.remove("speed");
        m_userData.insert("downloadOpened", true);
        emit progress(MT_FTP_DOWNLOAD, m_percent, m_userData);
        m_userData.remove("downloadOpened");
        if(m_total >= 0 && seekOffset >= m_total) {
            // Equal sizes still require a successful close. Oversized partial files
            // are rejected by the same final size check without appending anything.
            return 0;
        }
        if(seekOffset > 0 && sftp_seek64(m_rfile, seekOffset) < 0) {
            return -8;
        }

        sftp_file_set_nonblocking(m_rfile);
        m_asyncRequest = sftp_async_read_begin(m_rfile, MAX_BUFFER);
        if(m_asyncRequest < 0) {
            return -9;
        }
        return 1;
    }

    int _runDownloading() {
        if(m_abort) {
            return -999;
        }
        if(m_rfile == nullptr) {
            return -1;
        }
        QByteArray buf(MAX_BUFFER, Qt::Uninitialized);
        int n = sftp_async_read(m_rfile, buf.data(), buf.length(), m_asyncRequest);
        if(n <= 0){
            return n;
        }
        if(m_lfile.write(buf.constData(), n) != n) {
            m_userData.insert("errorString", m_lfile.errorString());
            return -10;
        }
        m_speedPerSecond += n;
        m_speedBytes += n;
        m_asyncRequest = sftp_async_read_begin(m_rfile, MAX_BUFFER);
        if(m_asyncRequest < 0) {
            return -9;
        }
        const qint64 received = m_lfile.pos();
        const qint64 elapsedMs = m_progressTimer.elapsed();
        const bool speedTick = (elapsedMs >= 250);
        if(m_total > 0) {
            const int v = SftpUploadPolicy::downloadProgress(received, m_total);
            if(speedTick || v != m_percent) {
                m_percent = v;
                m_userData.insert("transferred", received);
                m_userData.insert("total", m_total);
                if(speedTick) {
                    const double bps = (elapsedMs > 0) ? (double(m_speedBytes) * 1000.0 / double(elapsedMs)) : 0.0;
                    m_userData.insert("speed", bps);
                    m_speedPerSecond = 0;
                    m_speedBytes = 0;
                    m_tickLast = QDateTime::currentSecsSinceEpoch();
                    m_progressTimer.restart();
                }
                emit progress(MT_FTP_DOWNLOAD, v, m_userData);
            }
        }else if(speedTick) {
            const double bps = (elapsedMs > 0) ? (double(m_speedBytes) * 1000.0 / double(elapsedMs)) : 0.0;
            m_userData.insert("transferred", received);
            m_userData.insert("total", m_total);
            m_userData.insert("speed", bps);
            m_speedPerSecond = 0;
            m_speedBytes = 0;
            m_tickLast = QDateTime::currentSecsSinceEpoch();
            m_progressTimer.restart();
            emit progress(MT_FTP_DOWNLOAD, 0, m_userData);
        }
        return n;
    }


    int finalizeStagedUpload() {
        if(m_uploadTempRemote.isEmpty() || m_uploadFinalRemote.isEmpty()) {
            return 0;
        }
        if(isTaskAborted(m_activeUploadAbortGen)) {
            sftp_unlink(m_sftp, m_uploadTempRemote);
            return -999;
        }
        if(m_hasUploadPreserveMode && m_uploadPolicy == QWoSshFtp::TP_Override) {
            // Restore exact original file permissions (including 0755 or 0000) before swap;
            // if chmod fails and staged permissions do not match, abort instead of degrading permissions.
            int chmodErr = sftp_chmod(m_sftp, m_uploadTempRemote, m_uploadPreserveMode);
            if(isTaskAborted(m_activeUploadAbortGen)) {
                sftp_unlink(m_sftp, m_uploadTempRemote);
                return -999;
            }
            if(chmodErr != SSH_NO_ERROR) {
                bool permsMatch = false;
                sftp_attributes stAttr = sftp_lstat(m_sftp, m_uploadTempRemote);
                if(stAttr != nullptr) {
                    permsMatch = (stAttr->flags & SSH_FILEXFER_ATTR_PERMISSIONS)
                                 && ((stAttr->permissions & 0777) == m_uploadPreserveMode);
                    sftp_attributes_free(stAttr);
                }
                if(!permsMatch) {
                    sftp_unlink(m_sftp, m_uploadTempRemote);
                    m_userData.insert("errorString",
                        tr("Failed to preserve remote file permissions (%1); upload aborted to protect the original file.")
                            .arg(QString::number(m_uploadPreserveMode, 8).rightJustified(4, QLatin1Char('0'))));
                    return -3;
                }
            }
        }
        if(isTaskAborted(m_activeUploadAbortGen)) {
            sftp_unlink(m_sftp, m_uploadTempRemote);
            return -999;
        }
        SftpUploadPolicy::SftpStageOps ops;
        ops.isAborted = [this]() -> bool {
            return isTaskAborted(m_activeUploadAbortGen);
        };
        ops.statState = [this](const QByteArray &path) -> SftpUploadPolicy::SftpStatState {
            sftp_attributes lattr = sftp_lstat(m_sftp, path);
            if(lattr != nullptr) {
                const uint8_t ltype = lattr->type;
                sftp_attributes_free(lattr);
                if(ltype == SSH_FILEXFER_TYPE_DIRECTORY) {
                    return SftpUploadPolicy::SftpStatState::ExistsDirectory;
                }
                if(ltype == SSH_FILEXFER_TYPE_SYMLINK) {
                    sftp_attributes targetAttr = sftp_stat(m_sftp, path);
                    if(targetAttr != nullptr) {
                        const bool isDir = (targetAttr->type == SSH_FILEXFER_TYPE_DIRECTORY);
                        sftp_attributes_free(targetAttr);
                        if(isDir) {
                            return SftpUploadPolicy::SftpStatState::ExistsDirectory;
                        }
                    }
                }
                return SftpUploadPolicy::SftpStatState::Exists;
            }
            int err = sftp_get_error(m_sftp);
            if(err == SSH_FX_NO_CONNECTION || err == SSH_FX_CONNECTION_LOST || !channelValid()) {
                return SftpUploadPolicy::SftpStatState::Error;
            }
            if(err == SSH_FX_NO_SUCH_FILE || err == SSH_FX_NO_SUCH_PATH) {
                return SftpUploadPolicy::SftpStatState::NotFound;
            }
            return SftpUploadPolicy::SftpStatState::Error;
        };
        ops.renameFile = [this](const QByteArray &from, const QByteArray &to) -> bool {
            return sftp_rename(m_sftp, from, to) == SSH_NO_ERROR;
        };
        ops.unlinkFile = [this](const QByteArray &path) -> bool {
            return sftp_unlink(m_sftp, path) == SSH_NO_ERROR;
        };

        const SftpUploadPolicy::SftpStageFinalizeResult res = SftpUploadPolicy::finalizeStagedUpload(
            m_uploadTempRemote,
            m_uploadFinalRemote,
            m_uploadPolicy == QWoSshFtp::TP_CreateExclusive,
            ops);

        switch(res.status) {
        case SftpUploadPolicy::SftpStageFinalizeStatus::Ok:
            return 0;
        case SftpUploadPolicy::SftpStageFinalizeStatus::Aborted:
            return -999;
        case SftpUploadPolicy::SftpStageFinalizeStatus::AlreadyExists:
            m_userData.insert("errorString", tr("Remote file already exists. Upload stopped to prevent silent overwrite."));
            break;
        case SftpUploadPolicy::SftpStageFinalizeStatus::TargetIsDirectory:
            m_userData.insert("errorString", tr("Remote target is a directory; cannot overwrite a directory with a file."));
            break;
        case SftpUploadPolicy::SftpStageFinalizeStatus::StatFailed:
            m_userData.insert("errorString", tr("Failed to verify remote target file before finalizing upload; the original file was preserved."));
            break;
        case SftpUploadPolicy::SftpStageFinalizeStatus::RenameFailedOriginalPreserved:
            m_userData.insert("errorString", tr("Failed to replace remote file via rename; the original file was preserved."));
            break;
        case SftpUploadPolicy::SftpStageFinalizeStatus::RollbackFailed:
            m_userData.insert("errorString", tr("Failed to replace remote file and rollback also failed. The original file backup is preserved at: %1").arg(QString::fromUtf8(res.backupPath)));
            break;
        }
        return res.code;
    }

    int runUpload(const QByteArray& local, const QByteArray& remote, int policy, const QVariantMap& user) {
        const int taskAbortGen = user.value("_abortGen", -1).toInt();
        m_userData = user;
        m_userData.remove("_abortGen");
        m_errorString.clear();
        m_uploadFinalRemote.clear();
        m_uploadTempRemote.clear();
        m_uploadPolicy = policy;
        m_uploadPreserveMode = 0;
        m_hasUploadPreserveMode = false;
        m_activeUploadAbortGen = taskAbortGen;
        if(isChannelStopping()
           || (taskAbortGen >= 0 && m_abortGen.loadAcquire() != taskAbortGen)
           || (taskAbortGen < 0 && m_abortFlag.loadAcquire() != 0)) {
            handleCommandStart(MT_FTP_UPLOAD, m_userData);
            m_opAsync = eNone;
            handleCommandFinish(MT_FTP_UPLOAD, reasonResult(-999, m_userData));
            return -999;
        }
        m_abort = false;
        handleCommandStart(MT_FTP_UPLOAD, m_userData);
        emit progress(MT_FTP_UPLOAD, 0, m_userData);
        m_opAsync = eUpload;
        int code = _runUpload(local, remote, policy, m_userData);
        if(code <= 0) {
            m_uploadFinalRemote.clear();
            m_uploadTempRemote.clear();
            m_uploadPreserveMode = 0;
            m_hasUploadPreserveMode = false;
            m_opAsync = eNone;
            handleCommandFinish(MT_FTP_UPLOAD, reasonResult(code, m_userData));
        }
        return code;
    }

    int _runUpload(const QByteArray& local, const QByteArray& _remote, int policy, QVariantMap& user) {
        // 1. Validate and open local file FIRST so a local failure never creates or truncates the remote file.
        if(m_lfile.isOpen()) {
            m_lfile.close();
        }
        m_lfile.setFileName(local);
        if(!m_lfile.open(QFile::ReadOnly)) {
            QString errString = m_lfile.errorString();
            m_userData.insert("errorString", errString);
            return -2;
        }

        QByteArray remote = canonicalizePath(_remote);
        if(remote.isEmpty()) {
            m_lfile.close();
            return -1;
        }
        qint64 fileOffset = 0;
        bool remoteExists = false;
        sftp_attributes attr = sftp_stat(m_sftp, remote);
        if(attr == nullptr) {
            int err = sftp_get_error(m_sftp);
            if(err == SSH_FX_NO_CONNECTION || err == SSH_FX_CONNECTION_LOST || !channelValid()) {
                m_lfile.close();
                return -1;
            }
            sftp_attributes lattr = sftp_lstat(m_sftp, remote);
            if(lattr != nullptr) {
                const uint8_t ltype = lattr->type;
                const uint32_t lflags = lattr->flags;
                const uint64_t lsize = lattr->size;
                const uint32_t lperms = lattr->permissions & 0777;
                sftp_attributes_free(lattr);
                if(ltype == SSH_FILEXFER_TYPE_DIRECTORY) {
                    m_lfile.close();
                    m_userData.insert("errorString", tr("Remote target is a directory; cannot overwrite a directory with a file."));
                    return -1;
                }
                if(policy == QWoSshFtp::TP_CreateExclusive) {
                    m_lfile.close();
                    m_userData.insert("errorString", tr("Remote file already exists. Upload stopped to prevent silent overwrite."));
                    return -1;
                }
                if(policy == QWoSshFtp::TP_Append) {
                    // TP_Append MUST have a verified remote file size; never resume with fileOffset=0 when target exists!
                    if(ltype != SSH_FILEXFER_TYPE_REGULAR || !(lflags & SSH_FILEXFER_ATTR_SIZE)) {
                        m_lfile.close();
                        m_userData.insert("errorString", tr("Failed to determine remote file size for resume; upload aborted to prevent duplicate data."));
                        return -1;
                    }
                    fileOffset = qint64(lsize);
                }else if(policy == QWoSshFtp::TP_Override && (lflags & SSH_FILEXFER_ATTR_PERMISSIONS)) {
                    m_hasUploadPreserveMode = true;
                    m_uploadPreserveMode = lperms;
                }
                remoteExists = true;
            }else{
                int lerr = sftp_get_error(m_sftp);
                if(lerr != SSH_FX_NO_SUCH_FILE && lerr != SSH_FX_NO_SUCH_PATH) {
                    m_lfile.close();
                    m_userData.insert("errorString", tr("Failed to verify remote target file before upload; upload aborted."));
                    return -1;
                }
                // Confirmed target does not exist yet: best-effort create parent directory.
                QString path = QDir::cleanPath(remote);
                int slashPos = path.lastIndexOf('/');
                if(slashPos > 0) {
                    sftp_mkdir(m_sftp, path.left(slashPos).toUtf8(), 0x1FF);
                }
            }
        }else{
            if(attr->type == SSH_FILEXFER_TYPE_DIRECTORY) {
                sftp_attributes_free(attr);
                m_lfile.close();
                m_userData.insert("errorString", tr("Remote target is a directory; cannot overwrite a directory with a file."));
                return -1;
            }
            const uint32_t aflags = attr->flags;
            const uint64_t asize = attr->size;
            const uint32_t existingPerms = attr->permissions & 0777;
            sftp_attributes_free(attr);
            remoteExists = true;
            if(policy == QWoSshFtp::TP_CreateExclusive) {
                m_lfile.close();
                m_userData.insert("errorString", tr("Remote file already exists. Upload stopped to prevent silent overwrite."));
                return -1;
            }else if(policy == QWoSshFtp::TP_Override) {
                fileOffset = 0;
                if(aflags & SSH_FILEXFER_ATTR_PERMISSIONS) {
                    m_hasUploadPreserveMode = true;
                    m_uploadPreserveMode = existingPerms;
                }
            }else if(policy == QWoSshFtp::TP_Append) {
                if(!(aflags & SSH_FILEXFER_ATTR_SIZE)) {
                    m_lfile.close();
                    m_userData.insert("errorString", tr("Failed to determine remote file size for resume; upload aborted to prevent duplicate data."));
                    return -1;
                }
                fileOffset = qint64(asize);
            }
        }

        if(policy == QWoSshFtp::TP_Append && remoteExists) {
            const qint64 localSize = m_lfile.size();
            if(fileOffset > localSize) {
                m_lfile.close();
                m_userData.insert("errorString", tr("Remote file is larger than local file; resume aborted to prevent data corruption."));
                return -1;
            }
            if(fileOffset == localSize) {
                m_lfile.close();
                emit progress(MT_FTP_UPLOAD, 100, m_userData);
                return 0;
            }
        }

        // 2. All non-append uploads (including 0-byte files and callers without uploadToken such as remote
        //    file edit sync) stage into a per-upload temporary file and NEVER fall back to truncating remote.
        const SftpUploadPolicy::SftpUploadOpenMode openMode = (policy == QWoSshFtp::TP_Append)
            ? SftpUploadPolicy::SftpUploadOpenMode::DirectAppend
            : ((policy == QWoSshFtp::TP_CreateExclusive)
                ? SftpUploadPolicy::SftpUploadOpenMode::StagedCreateExclusive
                : SftpUploadPolicy::SftpUploadOpenMode::StagedOverwrite);
        const QByteArray token = user.value("uploadToken").toString().toUtf8();
        // Keep owner rw (0600) while writing staged .part even if original was 0000/0444; exact mode is restored before swap.
        const uint32_t openPerms = m_hasUploadPreserveMode ? (m_uploadPreserveMode | 0600) : 0600;
        const SftpUploadPolicy::SftpUploadOpenResult openRes = SftpUploadPolicy::openUploadTarget(
            remote, openMode, remoteExists, token,
            [this, openPerms](const QByteArray &path, SftpUploadPolicy::SftpOpenIntent intent) -> void * {
                int flags = O_WRONLY | O_APPEND;
                switch(intent) {
                case SftpUploadPolicy::SftpOpenIntent::CreateTruncateStaging:
                    flags = O_WRONLY | O_CREAT | O_TRUNC;
                    break;
                case SftpUploadPolicy::SftpOpenIntent::AppendExisting:
                    flags = O_WRONLY | O_APPEND;
                    break;
                case SftpUploadPolicy::SftpOpenIntent::CreateOrAppend:
                    flags = O_WRONLY | O_CREAT | O_APPEND;
                    break;
                }
                return sftp_open(m_sftp, path, flags, openPerms);
            });

        if(openRes.handle == nullptr) {
            m_lfile.close();
            if(openRes.stagingCreateFailed) {
                m_userData.insert("errorString", tr("Failed to create temporary staging file on server; upload aborted to protect the existing remote file."));
            }else if(openRes.invalidPath) {
                m_userData.insert("errorString", tr("Invalid remote upload path."));
            }
            return -1;
        }
        sftp_file wf = static_cast<sftp_file>(openRes.handle);
        if(!openRes.tempPath.isEmpty()) {
            m_uploadFinalRemote = remote;
            m_uploadTempRemote = openRes.tempPath;
            m_uploadPolicy = policy;
        }

        if(m_lfile.size() == 0) {
            int closeErr = sftp_close(wf);
            m_lfile.close();
            if(closeErr != SSH_NO_ERROR) {
                if(!m_uploadTempRemote.isEmpty()) {
                    sftp_unlink(m_sftp, m_uploadTempRemote);
                }
                return -3;
            }
            if(!m_uploadTempRemote.isEmpty()) {
                int fin = finalizeStagedUpload();
                if(fin < 0) {
                    return fin;
                }
            }
            emit progress(MT_FTP_UPLOAD, 100, m_userData);
            return 0;
        }

        if(fileOffset > 0 && m_uploadTempRemote.isEmpty()) {
            if(sftp_seek64(wf, fileOffset) != SSH_OK) {
                sftp_close(wf);
                m_lfile.close();
                return -4;
            }
            if(!m_lfile.seek(fileOffset)) {
                sftp_close(wf);
                m_lfile.close();
                return -5;
            }
        }
        m_rfile = wf;
        m_total = m_lfile.size();
        m_percent = (m_total > 0) ? int(m_lfile.pos() * 100 / m_total) : 100;
        m_speedPerSecond = 0;
        m_speedBytes = 0;
        m_tickLast = QDateTime::currentSecsSinceEpoch();
        m_progressTimer.start();
        m_userData.insert("transferred", m_lfile.pos());
        m_userData.insert("total", m_total);
        m_userData.remove("speed");
        emit progress(MT_FTP_UPLOAD, m_percent, m_userData);
        return uploadNext(user) ? 1 : 0;
    }

    int _runUploading(QVariantMap& user) {
        if(isTaskAborted(m_activeUploadAbortGen)) {
            return -999;
        }
        if(m_rfile == nullptr) {
            return -1;
        }
        if(!m_lfile.isOpen()) {
            return -1;
        }
        if(m_lfile.atEnd()) {
           return 0;
        }
        char buffer[SFTP_WRITE_CHUNK];
        qint64 n = m_lfile.read(buffer, SFTP_WRITE_CHUNK);
        if(n < 0) {
            m_userData.insert("errorString", m_lfile.errorString());
            return -2;
        }
        if(n == 0) {
            return 0;
        }
        qint64 written = 0;
        while(written < n) {
            if(isTaskAborted(m_activeUploadAbortGen)) {
                return -999;
            }
            ssize_t err = sftp_write(m_rfile, buffer + written, size_t(n - written));
            if(err <= 0) {
                if(m_sftp && sftp_get_error(m_sftp) == 0 && m_sftp->session) {
                    QString sshErr = QString::fromUtf8(ssh_get_error(m_sftp->session));
                    if(!sshErr.isEmpty()) {
                        m_userData.insert("errorString", sshErr);
                    }
                }
                return -2;
            }
            written += err;
        }
        m_speedPerSecond += int(n);
        m_speedBytes += n;
        const qint64 sent = m_lfile.pos();
        const int v = (m_total > 0) ? int(sent * 100 / m_total) : 100;
        const qint64 elapsedMs = m_progressTimer.elapsed();
        const bool speedTick = (elapsedMs >= 250);
        if(speedTick || v != m_percent) {
            m_percent = v;
            m_userData.insert("transferred", sent);
            m_userData.insert("total", m_total);
            if(speedTick) {
                const double bps = (elapsedMs > 0) ? (double(m_speedBytes) * 1000.0 / double(elapsedMs)) : 0.0;
                m_userData.insert("speed", bps);
                m_speedPerSecond = 0;
                m_speedBytes = 0;
                m_tickLast = QDateTime::currentSecsSinceEpoch();
                m_progressTimer.restart();
            }
            emit progress(MT_FTP_UPLOAD, v, m_userData);
        }
        return uploadNext(user) ? 1 : 0;
    }

    int runStatFiles(const QByteArray& remoteDir, const QList<QByteArray>& names, const QVariantMap& user) {
        m_abort = false;
        m_userData = user;
        m_errorString.clear();
        handleCommandStart(MT_FTP_STAT_FILES, user);
        int code = _runStatFiles(remoteDir, names, m_userData);
        handleCommandFinish(MT_FTP_STAT_FILES, reasonResult(code, m_userData));
        return code;
    }

    int _runStatFiles(const QByteArray& _remoteDir, const QList<QByteArray>& names, QVariantMap& user) {
        QByteArray dirPath = canonicalizePath(_remoteDir);
        if(dirPath.isEmpty()) {
            return -1;
        }
        auto attrToMap = [this](sftp_attributes attr) -> QVariantMap {
            QVariantMap info;
            QByteArray perm = filePermissionToText(attr->type, attr->permissions);
            QString typeStr = perm.isEmpty() ? QStringLiteral("-") : QString(QChar(perm.at(0)));
            qint64 mtime = qMax(qint64(attr->mtime), qint64(attr->mtime64));
            if(mtime < 10) {
                mtime = qMax(qint64(attr->atime), qint64(attr->atime64));
            }
            info.insert("type", typeStr);
            info.insert("size", qint64(attr->size));
            info.insert("mtime", mtime);
            return info;
        };
        auto joinRemotePath = [&](const QByteArray& name) -> QByteArray {
            if(dirPath == "/") {
                return "/" + name;
            }
            return dirPath + "/" + name;
        };

        auto isNotFoundError = [](int err) -> bool {
            return err == SSH_FX_NO_SUCH_FILE || err == SSH_FX_NO_SUCH_PATH;
        };

        QVariantMap existing;
        bool usedOpenDir = false;
        if(names.size() > 10) {
            sftp_dir dir = sftp_opendir(m_sftp, dirPath);
            if(dir != nullptr) {
                usedOpenDir = true;
                QSet<QByteArray> wanted;
                wanted.reserve(names.size());
                for(const QByteArray& n : names) {
                    wanted.insert(n);
                }
                sftp_attributes attr = nullptr;
                while((attr = sftp_readdir(m_sftp, dir)) != nullptr && !m_abort) {
                    QByteArray entryName(attr->name ? attr->name : "");
                    if(wanted.contains(entryName)) {
                        if(attr->type == SSH_FILEXFER_TYPE_SYMLINK) {
                            sftp_attributes targetAttr = sftp_stat(m_sftp, joinRemotePath(entryName));
                            if(targetAttr != nullptr) {
                                existing.insert(QString::fromUtf8(entryName), attrToMap(targetAttr));
                                sftp_attributes_free(targetAttr);
                            }else{
                                existing.insert(QString::fromUtf8(entryName), attrToMap(attr));
                            }
                        }else{
                            existing.insert(QString::fromUtf8(entryName), attrToMap(attr));
                        }
                    }
                    sftp_attributes_free(attr);
                }
                const bool reachedEof = (sftp_dir_eof(dir) != 0);
                const int closeErr = sftp_closedir(dir);
                if(m_abort) {
                    return -999;
                }
                if(!reachedEof || closeErr != SSH_NO_ERROR) {
                    if(user.value("errorString").toString().isEmpty()) {
                        user.insert("errorString", tr("Failed to read remote directory completely before upload."));
                    }
                    return -2;
                }
            }else{
                int err = sftp_get_error(m_sftp);
                if(err == SSH_FX_NO_CONNECTION || err == SSH_FX_CONNECTION_LOST || !channelValid()) {
                    return -1;
                }
            }
        }

        if(!usedOpenDir) {
            for(const QByteArray& name : names) {
                if(m_abort) {
                    return -999;
                }
                if(name.isEmpty()) {
                    continue;
                }
                QByteArray fullPath = joinRemotePath(name);
                sftp_attributes attr = sftp_stat(m_sftp, fullPath);
                if(attr == nullptr) {
                    int err = sftp_get_error(m_sftp);
                    if(err == SSH_FX_NO_CONNECTION || err == SSH_FX_CONNECTION_LOST || !channelValid()) {
                        return -1;
                    }
                    attr = sftp_lstat(m_sftp, fullPath);
                    if(attr == nullptr) {
                        err = sftp_get_error(m_sftp);
                        if(err == SSH_FX_NO_CONNECTION || err == SSH_FX_CONNECTION_LOST || !channelValid()) {
                            return -1;
                        }
                        if(isNotFoundError(err)) {
                            continue;
                        }
                        user.insert("failedFile", QString::fromUtf8(name));
                        return -2;
                    }
                }
                existing.insert(QString::fromUtf8(name), attrToMap(attr));
                sftp_attributes_free(attr);
            }
        }

        user.insert("existingFiles", existing);
        return 0;
    }

    int runFileInfo(const QByteArray& path, const QVariantMap& user) {
        m_abort = false;
        m_userData = user;
        m_errorString.clear();
        handleCommandStart(MT_FTP_FILE_INFO, user);
        int code = _runFileInfo(path, m_userData);
        handleCommandFinish(MT_FTP_FILE_INFO, reasonResult(code, m_userData));
        return code;
    }

    int _runFileInfo(const QByteArray& _path, QVariantMap& user) {
        QByteArray path = canonicalizePath(_path);
        if(path.isEmpty()) {
            return -1;
        }
        sftp_attributes attr = sftp_stat(m_sftp, path);
        if(attr == nullptr) {
            return -1;
        }
        int ownerMax = 0, groupMax = 0, sizeMax = 0, dateMax = 0, nameMax = 0;
        QList<QByteArray> item;
        {
            QByteArray longName(attr->longname);
            QByteArray type = filePermissionToText(attr->type, attr->permissions);
            QByteArray owner(attr->owner);
            QByteArray group(attr->group);
            QByteArray size(QByteArray::number(qint64(attr->size)));
            qint64 mtime = qMax(qint64(attr->mtime), qint64(attr->mtime64));
            if(mtime < 10) {
                mtime = qMax(qint64(attr->atime), qint64(attr->atime64));
            }
            //QDateTime dt = QDateTime::fromMSecsSinceEpoch(mtime * 1000);
            //QByteArray date = dt.toString("dd.MM.yyyy hh:mm:ss").toLatin1();
            QByteArray date = QByteArray::number(mtime);
            QByteArray name(attr->name);
            if(ownerMax < owner.length()) {
                ownerMax = owner.length();
            }
            if(groupMax < group.length()) {
                groupMax = group.length();
            }
            if(sizeMax < size.length()) {
                sizeMax = size.length();
            }
            if(dateMax < date.length()) {
                dateMax = date.length();
            }
            if(nameMax < name.length()) {
                nameMax = name.length();
            }
            item.append(longName);
            item.append(type);
            item.append(owner);
            item.append(group);
            item.append(size);
            item.append(date);
            item.append(name);
        }
        sftp_attributes_free(attr);
        QVariantMap mdata;
        {
            QByteArray longName = item.at(0);
            mdata.insert("longName", item.at(0));
            QString label = item.at(1);
            mdata.insert("type", QString("%1").arg(label.at(0)));
            mdata.insert("permission", label);
            {
                QByteArray owner = item.at(2);
                mdata.insert("owner", owner);
                int nleft = (ownerMax + 7) / 8 * 8 + 1 - owner.length();
                for(int i = 0; i < nleft; i++) {
                    owner.prepend(QChar::Space);
                }
                label.append(owner);
            }
            {
                QByteArray group = item.at(3);
                mdata.insert("group", group);
                int nleft = (groupMax + 7) / 8 * 8 + 1 - group.length();
                for(int i = 0; i < nleft; i++) {
                    group.prepend(QChar::Space);
                }
                label.append(group);
            }
            {
                QByteArray size = item.at(4);
                mdata.insert("size", size);
                int nleft = (sizeMax + 7) / 8 * 8 + 1 - size.length();
                for(int i = 0; i < nleft; i++) {
                    size.prepend(QChar::Space);
                }
                label.append(size);
            }
            {
                QByteArray date = item.at(5);
                mdata.insert("date", date);
                int nleft = (dateMax + 7) / 8 * 8 + 1 - date.length();
                for(int i = 0; i < nleft; i++) {
                    date.prepend(QChar::Space);
                }
                label.append(date);
            }
            {
                QByteArray name = item.at(6);
                mdata.insert("name", name);
                int nleft = (nameMax + 7) / 8 * 8 + 1 - name.length();
                for(int i = 0; i < nleft; i++) {
                    name.prepend(QChar::Space);
                }
                label.append(name);
            }
        }
        char *tmp = sftp_canonicalize_path(m_sftp, path);
        if(tmp == nullptr) {
            return -2;
        }
        mdata.insert("absPath", QByteArray(tmp));
        user.insert("fileInfo", mdata);
        ssh_string_free_char(tmp);
        return 0;
    }

    int runUnlink(const QByteArray& path, const QVariantMap& user) {
        m_abort = false;
        m_userData = user;
        m_errorString.clear();
        handleCommandStart(MT_FTP_UNLINK, user);
        int code = _runUnlink(path, m_userData);
        handleCommandFinish(MT_FTP_UNLINK, reasonResult(code, m_userData));
        return code;
    }

    int _runUnlink(const QByteArray& _path, QVariantMap& user) {
        QByteArray path = canonicalizePath(_path);
        if(path.isEmpty()) {
            return -1;
        }
        if(sftp_unlink(m_sftp, path) != SSH_OK) {
            return -2;
        }
        return 0;
    }

    int runRmDir(const QByteArray& path, const QVariantMap& user) {
        m_abort = false;
        m_userData = user;
        m_errorString.clear();
        m_rmDirNext.clear();
        handleCommandStart(MT_FTP_RMDIR, user);
        m_opAsync = eRmDir;
        int code = _runRmDir(path, true, m_userData);
        if(code <= 0) {
            m_opAsync = eNone;
            handleCommandFinish(MT_FTP_RMDIR, reasonResult(code, m_userData));
        }
        return code;
    }

    int _runRmDir(const QByteArray& _path, bool isDir, QVariantMap& user) {
        QByteArray path = canonicalizePath(_path);
        if(path.isEmpty()) {
            return -1;
        }
        if(!isDir) {
            if(sftp_unlink(m_sftp, path) != SSH_OK) {
                return -2;
            }
        }else{
            sftp_dir dir = sftp_opendir(m_sftp, path);
            if(dir == nullptr) {
                return -3;
            }
            sftp_attributes attr;
            QList<QVariantMap> files;
            while ((attr = sftp_readdir(m_sftp, dir)) != nullptr && !m_abort){
                QByteArray name = attr->name;
                if(name == "." || name == "..") {
                    continue;
                }
                QVariantMap dm;
                dm.insert("filePath", path + "/" + name);
                dm.insert("isDir", attr->type == 2);
                files.append(dm);
                sftp_attributes_free(attr);
            }
            if (sftp_closedir(dir) != SSH_NO_ERROR) {
                return -4;
            }
            if(m_abort) {
                return -999;
            }
            if(files.isEmpty()) {
                if(sftp_rmdir(m_sftp, path) != SSH_OK) {
                    return -5;
                }
            }else{
                QVariantMap dm;
                dm.insert("filePath", path);
                dm.insert("isDir", true);
                m_rmDirNext.append(dm);
                m_rmDirNext.append(files);
            }
        }
        return rmDirNext(user) ? 1 : 0;
    }

    int runMkDir(const QByteArray& path, int mode, const QVariantMap& user) {
        m_abort = false;
        m_userData = user;
        m_errorString.clear();
        handleCommandStart(MT_FTP_MKDIR, user);
        int code = _runMkDir(path, mode, m_userData);
        handleCommandFinish(MT_FTP_MKDIR, mkDirResult(code, user));
        return code;
    }

    int _runMkDir(const QByteArray& path, int mode, QVariantMap& user) {
        if(sftp_mkdir(m_sftp, path, mode) != SSH_OK) {
            if(user.value("ignoreExistingDir").toBool()) {
                sftp_attributes attr = sftp_stat(m_sftp, path);
                if(attr != nullptr) {
                    bool isDir = (attr->type == SSH_FILEXFER_TYPE_DIRECTORY);
                    sftp_attributes_free(attr);
                    if(isDir) {
                        return 0;
                    }
                }
            }
            return -1;
        }
        return 0;
    }    

    int runMkPath(const QByteArray& path, int mode, const QVariantMap& user) {
        m_abort = false;
        m_userData = user;
        m_errorString.clear();
        handleCommandStart(MT_FTP_MKPATH, user);
        int code = _runMkPath(path, mode, m_userData);
        handleCommandFinish(MT_FTP_MKPATH, reasonResult(code, m_userData));
        return code;
    }

    int _runMkPath(const QByteArray& _path, int mode, QVariantMap& user) {
        QByteArray path = canonicalizePath(_path);
        if(path.isEmpty()) {
            return -1;
        }
        QByteArrayList names = path.split('/');
        if(names.isEmpty()) {
            return 0;
        }
        QByteArray mkpath = names.takeFirst();
        for(int i = 0; i < names.length(); i++) {
            QByteArray tmp = names.at(i);
            if(tmp.isEmpty()) {
                continue;
            }
            mkpath = mkpath + "/" + tmp;
            if(sftp_mkdir(m_sftp, mkpath, mode) != SSH_OK) {
                int err = sftp_get_error(m_sftp);
                if(err == SSH_FX_FILE_ALREADY_EXISTS) {
                    continue;
                }
                return -2;
            }
        }

        return 0;
    }

    int runRename(const QByteArray& nameOld, const QByteArray& nameNew, const QVariantMap& user) {
        m_abort = false;
        m_userData = user;
        m_errorString.clear();
        handleCommandStart(MT_FTP_RENAME, user);
        int code = _runRename(nameOld, nameNew, m_userData);
        handleCommandFinish(MT_FTP_RENAME, reasonResult(code, m_userData));
        return code;
    }

    int _runRename(const QByteArray& _nameOld, const QByteArray& _nameNew, QVariantMap& user) {
        QByteArray nameOld = canonicalizePath(_nameOld);
        if(nameOld.isEmpty()) {
            return -1;
        }
        QByteArray nameNew = canonicalizePath(_nameNew);
        if(nameNew.isEmpty()) {
            return -1;
        }
        int err = sftp_rename(m_sftp, nameOld, nameNew);
        if(err == SSH_NO_ERROR) {
            return 0;
        }
        return -1;
    }

    int runSymlink(const QByteArray& target, const QByteArray& dest, const QVariantMap& user) {
        m_abort = false;
        m_userData = user;
        m_errorString.clear();
        handleCommandStart(MT_FTP_SYMLINK, user);
        int code = _runSymlink(target, dest, m_userData);
        handleCommandFinish(MT_FTP_SYMLINK, reasonResult(code, m_userData));
        return code;
    }

    int _runSymlink(const QByteArray& _target, const QByteArray& _dest, QVariantMap& user) {
        QByteArray target = canonicalizePath(_target);
        if(target.isEmpty()) {
            return -1;
        }
        QByteArray dest = canonicalizePath(_dest);
        if(dest.isEmpty()) {
            return -1;
        }
        int err = sftp_symlink(m_sftp, target, dest);
        if(err == SSH_NO_ERROR) {
            return 0;
        }
        return -1;
    }

    int runChmod(const QByteArray& path, int permission, bool subdirs, const QVariantMap& user) {
        m_abort = false;
        m_userData = user;
        m_errorString.clear();
        handleCommandStart(MT_FTP_CHMOD, user);
        m_chmodFolderNext.clear();
        m_opAsync = eChmodFile;
        int code = _runChmod(path, permission, subdirs, m_userData);
        if(code <= 0) {
            m_opAsync = eNone;
            m_chmodFolderNext.clear();
            handleCommandFinish(MT_FTP_CHMOD, reasonResult(code, m_userData));
        }
        return code;
    }

    int _runChmod(const QByteArray& _path, int permission, bool subdirs, QVariantMap& user) {
        QByteArray path = canonicalizePath(_path);
        if(path.isEmpty()) {
            return -1;
        }
        int err = sftp_chmod(m_sftp, path, permission);
        if(!subdirs) {
            if(err == SSH_NO_ERROR) {
                return 0;
            }
            return -2;
        }
        if(err != SSH_NO_ERROR) {
            return -3;
        }
        sftp_dir dir = sftp_opendir(m_sftp, path);
        if(dir == nullptr) {
            return -4;
        }
        sftp_attributes attr;
        QByteArrayList files;
        while ((attr = sftp_readdir(m_sftp, dir)) != nullptr && !m_abort){
            QByteArray name = attr->name;
            if(name.isEmpty() || name == "." || name == ".."
               || name.contains('/') || name.contains('\\') || name.contains('\0')) {
                sftp_attributes_free(attr);
                continue;
            }
            if(attr->type == 2) {
                ChmodFolderNext next;
                next.path = path + "/" + name;
                next.permission = permission;
                m_chmodFolderNext.append(next);
            }else{
                QByteArray filePath = path + "/" + name;
                files.append(filePath);
            }
            sftp_attributes_free(attr);
        }
        if (sftp_closedir(dir) != SSH_NO_ERROR) {
            return -3;
        }
        if(m_abort) {
            return -999;
        }
        for(auto it = files.begin(); it != files.end(); it++) {
            QByteArray file = *it;
            int err = sftp_chmod(m_sftp, file, permission);
            if(err == SSH_REQUEST_DENIED || err == SSH_NO_ERROR) {
                continue;
            }
            return -3;
        }

        return chmodFolderNext(user) ? 1 : 0;
    }


    virtual bool handleOpen(void *session){
        if(isAborted()) {
            return false;
        }
        ssh_session sshSess = ssh_session(session);
        // Cap the entire SFTP handshake (channel open + banner drain + sftp_init) to 4s total,
        // and check the cross-thread atomic abort flag at every step so cancelling takes effect immediately.
        static const qint64 kTotalOpenBudgetMs = 4000;
        QElapsedTimer deadline;
        deadline.start();
        long sftpInitTimeoutSec = 4;
        long normalTimeoutSec = 15;
        ssh_options_set(sshSess, SSH_OPTIONS_TIMEOUT, &sftpInitTimeoutSec);

        sftp_session sftp = sftp_new(sshSess);
        if (sftp == nullptr) {
            ssh_options_set(sshSess, SSH_OPTIONS_TIMEOUT, &normalTimeoutSec);
            if(!isAborted()) {
                QVariantMap errMeta;
                errMeta.insert("sftpInitFailed", true);
                const QString sshErr = SftpUploadPolicy::sanitizeSshFallbackError(QString::fromUtf8(ssh_get_error(sshSess)));
                handleError(sshErr.isEmpty() ? tr("Error allocating SFTP session") : tr("Error allocating SFTP session: %1").arg(sshErr), errMeta);
            }
            return false;
        }
        if(isAborted() || deadline.elapsed() >= kTotalOpenBudgetMs) {
            ssh_options_set(sshSess, SSH_OPTIONS_TIMEOUT, &normalTimeoutSec);
            if(!isAborted()) {
                QVariantMap errMeta;
                errMeta.insert("sftpInitFailed", true);
                handleError(tr("SFTP initialization timed out."), errMeta);
            }
            sftp_free(sftp);
            return false;
        }
        int n = 0;
        do{
            char msg[128];
            n = ssh_channel_read_timeout(sftp->channel, msg, 128, 0, 100);
        }while(n > 0 && !isAborted() && deadline.elapsed() < kTotalOpenBudgetMs);
        do{
            char msg[128];
            n = ssh_channel_read_timeout(sftp->channel, msg, 128, 1, 100);
        }while(n > 0 && !isAborted() && deadline.elapsed() < kTotalOpenBudgetMs);

        if(isAborted() || deadline.elapsed() >= kTotalOpenBudgetMs) {
            ssh_options_set(sshSess, SSH_OPTIONS_TIMEOUT, &normalTimeoutSec);
            if(!isAborted()) {
                QVariantMap errMeta;
                errMeta.insert("sftpInitFailed", true);
                handleError(tr("SFTP initialization timed out."), errMeta);
            }
            sftp_free(sftp);
            return false;
        }
        const qint64 remMs = kTotalOpenBudgetMs - deadline.elapsed();
        long remSec = long(qMax<qint64>(1, (remMs + 999) / 1000));
        ssh_options_set(sshSess, SSH_OPTIONS_TIMEOUT, &remSec);

        if(sftp_init(sftp) != SSH_OK) {
            ssh_options_set(sshSess, SSH_OPTIONS_TIMEOUT, &normalTimeoutSec);
            if(!isAborted()) {
                QVariantMap errMeta;
                errMeta.insert("sftpInitFailed", true);
                const QString sshErr = SftpUploadPolicy::sanitizeSshFallbackError(QString::fromUtf8(ssh_get_error(sshSess)));
                handleError(sshErr.isEmpty() ? tr("Error initializing SFTP session") : tr("Error initializing SFTP session: %1").arg(sshErr), errMeta);
            }
            sftp_free(sftp);
            return false;
        }
        ssh_options_set(sshSess, SSH_OPTIONS_TIMEOUT, &normalTimeoutSec);
        if(isAborted()) {
            // Cancelled during sftp_init(): tear down cleanly without starting any queued upload/overwrite.
            sftp_free(sftp);
            return false;
        }
        m_sftp = sftp;
        m_channel = m_sftp->channel;
        return true;
    }

    virtual void handleClose(int code){
        if(!m_closeState.testAndSetOrdered(ChannelRunning, ChannelClosing)) {
            return;
        }
        m_abort = true;
        m_channelStopping.storeRelease(1);
        m_abortFlag.storeRelease(1);
        int err = m_sftp ? sftp_get_error(m_sftp) : -1;
        m_lastCommandExitStatus = err == SSH_FX_OK ? 0 : -1;
        m_opAsync = eNone;
        m_asyncTasks.clear();
        if(m_rfile) {
            sftp_close(m_rfile);
            m_rfile = nullptr;
        }
        if(m_sftp) {
            sftp_free(m_sftp);
            m_sftp = nullptr;
        }
        m_channel = nullptr;
        m_uploadFinalRemote.clear();
        m_uploadTempRemote.clear();
        m_uploadPreserveMode = 0;
        m_hasUploadPreserveMode = false;
        m_lfile.close();
        // Keep m_closeState == ChannelClosing until the GUI thread runs onWorkerCloseCompleted()
        // so release() can NEVER destroy this object while the worker thread is still accessing it.
        QMetaObject::invokeMethod(this, "onWorkerCloseCompleted", Qt::QueuedConnection, Q_ARG(int, code));
    }

    virtual bool handleRead(){
        if(m_opAsync == eDownload){
            int n = _runDownloading();
            if(n != SSH_AGAIN && n <= 0) {
                finishDownload(n);
            }
            return true;
        }
        return true;
    }

    virtual bool handleRequest(struct MsgRequest& msg) {
        if(m_sftp == nullptr) {
            return false;
        }
        try {
            if(!isFtpFatal()) {
                _handleRequest(msg);
            }
            return !isFtpFatal();
        } catch (...) {
            return false;
        }
    }

    virtual bool _handleRequest(struct MsgRequest& msg) {
        int type = msg.type;
        QByteArray data = msg.data;
        if(type == MT_FTP_UPLOADNEXT) {
            QDataStream ds(data);
            QVariantMap user;
            ds >> user;
            int n = _runUploading(user);
            if(n <= 0){
                if(n < 0 && n != -999) {
                    // Preserve SFTP write error before sftp_close() clears sftp_get_error().
                    sftpLastError(m_userData);
                }
                int closeErr = SSH_NO_ERROR;
                if(m_rfile) {
                    closeErr = sftp_close(m_rfile);
                    m_rfile = nullptr;
                }
                m_lfile.close();
                m_opAsync = eNone;
                if(n == 0 && closeErr != SSH_NO_ERROR) {
                    n = -3;
                }
                if(n == 0 && !m_uploadTempRemote.isEmpty()) {
                    n = finalizeStagedUpload();
                }else if(n == -999 && !m_uploadTempRemote.isEmpty() && m_sftp) {
                    sftp_unlink(m_sftp, m_uploadTempRemote);
                }
                m_uploadFinalRemote.clear();
                m_uploadTempRemote.clear();
                m_uploadPreserveMode = 0;
                m_hasUploadPreserveMode = false;
                if(n == 0 && m_percent < 100) {
                    m_percent = 100;
                    emit progress(MT_FTP_UPLOAD, 100, m_userData);
                }
                QVariantMap finishUser = user;
                if(m_userData.contains("errorString")) {
                    finishUser.insert("errorString", m_userData.value("errorString"));
                }
                handleCommandFinish(MT_FTP_UPLOAD, reasonResult(n, finishUser));
            }
            return true;
        }else if(type == MT_FTP_LISTFILENEXT) {
            QDataStream ds(data);
            QVariantMap user;
            QByteArray path;
            ds >> path >> user;
            int n = _runListFile(path, user);
            if(n <= 0) {
                m_listFileNext.clear();
                m_opAsync = eNone;
                handleCommandFinish(MT_FTP_LISTFILE, reasonResult(n, user));
            }
            return true;
        }else if(type == MT_FTP_CHMODNEXT) {
            QDataStream ds(data);
            QVariantMap user;
            QByteArray path;
            int permission;
            ds >> path >> permission >> user;
            int n = _runChmod(path, permission, true, user);
            if(n <= 0) {
                m_chmodFolderNext.clear();
                m_opAsync = eNone;
                handleCommandFinish(MT_FTP_CHMOD, reasonResult(n, user));
            }
            return true;
        }else if(type == MT_FTP_REMOVEFILENEXT) {
            QDataStream ds(data);
            QVariantMap user;
            QByteArray path;
            bool isDir;
            ds >> path >> isDir >> user;
            int n = _runRmDir(path, isDir, user);
            if(n <= 0) {
                m_rmDirNext.clear();
                m_opAsync = eNone;
                handleCommandFinish(MT_FTP_RMDIR, reasonResult(n, user));
            }
            return true;
        }else if(type == MT_FTP_ABORT) {
            m_abort = true;
            return true;
        }

        if(m_opAsync != eNone) {
            m_asyncTasks.append(msg);
            return true;
        }

        if(type == MT_FTP_LISTFILE) {
            QDataStream ds(data);
            QByteArray path;
            QVariantMap user;
            ds >> path >> user;
            if(path.isEmpty()) {
                path = "~";
            }
            return runListFile(path, user);
        }else if(type == MT_FTP_OPENDIR) {
            QDataStream ds(data);
            QStringList paths;
            QVariantMap user;
            ds >> paths >> user;
            if(paths.isEmpty()) {
                paths.append("~");
            }
            return runOpenDir(paths, user);
        }else if(type == MT_FTP_MKDIR) {
            QDataStream ds(data);
            QByteArray path;
            QVariantMap user;
            int mode;
            ds >> path >> mode >> user;
            return runMkDir(path, mode, user);
        }else if(type == MT_FTP_MKPATH) {
            QDataStream ds(data);
            QByteArray path;
            QVariantMap user;
            int mode;
            ds >> path >> mode >> user;
            return runMkPath(path, mode, user);
        }else if(type == MT_FTP_RENAME) {
            QDataStream ds(data);
            QVariantMap user;
            QByteArray nameOld, nameNew;
            ds >> nameOld >> nameNew >> user;
            return runRename(nameOld, nameNew, user);
        }else if(type == MT_FTP_CHMOD) {
            QDataStream ds(data);
            QByteArray path;
            QVariantMap user;
            int permission;
            bool subdirs;
            ds >> path >> permission >> subdirs >> user;
            return runChmod(path, permission, subdirs, user);
        }else if(type == MT_FTP_RMDIR) {
            QDataStream ds(data);
            QByteArray path;
            QVariantMap user;
            ds >> path >> user;
            return runRmDir(path, user);
        }else if(type == MT_FTP_UNLINK) {
            QDataStream ds(data);
            QByteArray path;
            QVariantMap user;
            ds >> path >> user;
            return runUnlink(path, user);
        }else if(type == MT_FTP_SYMLINK) {
            QDataStream ds(data);
            QByteArray target;
            QByteArray dest;
            QVariantMap user;
            ds >> target >> dest >> user;
            return runSymlink(target, dest, user);
        }else if(type == MT_FTP_UPLOAD) {
            QDataStream ds(data);
            QByteArray local;
            QByteArray remote;
            QVariantMap user;
            int policy;
            ds >> local >> remote >> policy >> user;
            return runUpload(local, remote, policy, user);
        }else if(type == MT_FTP_DOWNLOAD) {
            QDataStream ds(data);
            QByteArray local;
            QByteArray remote;
            QVariantMap user;
            int policy;
            QString logFile;
            ds >> remote >> local >> policy >> user;
            return runDownload(remote, local, policy, user);
        }else if(type == MT_FTP_FILE_INFO) {
            QDataStream ds(data);
            QByteArray path;
            QVariantMap user;
            ds >> path >> user;
            return runFileInfo(path, user);
        }else if(type == MT_FTP_STAT_FILES) {
            QDataStream ds(data);
            QByteArray remoteDir;
            QList<QByteArray> names;
            QVariantMap user;
            ds >> remoteDir >> names >> user;
            return runStatFiles(remoteDir, names, user);
        }else if(type == MT_FTP_READ_FILE_CONTENT) {
            QDataStream ds(data);
            QByteArray path;
            qint64 offset, maxSize;
            QVariantMap user;
            ds >> path >> offset >> maxSize >> user;
            return runFileContent(path, offset, maxSize, user);
        }else if(type == MT_FTP_WRITE_FILE_CONTENT) {
            QDataStream ds(data);
            QByteArray path;
            QByteArray content;
            QVariantMap user;
            ds >> path >> content >> user;
            return runWriteFileContent(path, content, user);
        }
        return true;
    }

    virtual void* channel() {
        return m_channel;
    }
};

class QSshMultClient : public QSshInteractiveClient
{
private:
    QMap<ssh_channel, QPointer<QWoSshChannel>> m_all;
    QList<QPointer<QWoSshChannel>> tmp;
    QAtomicInt m_sshFd;
public:
    explicit QSshMultClient(const TargetInfo& ti, QObject *parent)
        : QSshInteractiveClient(ti, parent)
        , m_sshFd(-1) {

    }

    virtual ~QSshMultClient() {
    }

    void stop() override {
        QSshInteractiveClient::stop();
        int fd = m_sshFd.loadAcquire();
        if(fd >= 0) {
#ifdef Q_OS_WIN
            ::shutdown(static_cast<SOCKET>(fd), SD_BOTH);
#else
            ::shutdown(fd, SHUT_RDWR);
#endif
        }
    }

    bool open() {
        return true;
    }

    void removeAllChannel() {
        QMutexLocker locker(m_mtx);
        QList<QPointer<QWoSshChannel>> all = m_all.values();
        for(int i = 0; i < all.length(); i++) {
            QWoSshChannel *chn = all.at(i);
            if(chn) {
                chn->handleClose(0);
            }
        }
        m_all.clear();
        for(int i = 0; i < tmp.length(); i++) {
            QWoSshChannel *chn = tmp.at(i);
            if(chn) {
                chn->handleClose(0);
            }
        }
        tmp.clear();
    }

    void append(QWoSshChannel *cli) {
        QMutexLocker locker(m_mtx);
        push(MT_APPEND, QByteArray(), cli);
        tmp.append(cli);
    }

    void remove(QWoSshChannel* cli) {
        push(MT_REMOVE, QByteArray(), cli);
    }

    void customWrite(QWoSshChannel *cli, const QByteArray& data) {
        push(MT_CUSTOMDATA, data, cli);
    }

    void shellWrite(QWoSshChannel *cli, const QByteArray& data) {
        push(MT_PTYDATA, data, cli);
    }

    void shellSize(QWoSshChannel *cli, int cols, int rows) {
        QByteArray buf;
        QDataStream ds(&buf, QIODevice::WriteOnly);
        ds << cols << rows;
        push(MT_PTYSIZE, buf, cli);
    }
    void shellSignal(QWoSshChannel *cli, const QByteArray& sig) {
        QByteArray buf;
        QDataStream ds(&buf, QIODevice::WriteOnly);
        ds << sig;
        push(MT_SIGNAL, buf, cli);
    }
    void shellBreak(QWoSshChannel *cli, int length) {
        QByteArray buf;
        QDataStream ds(&buf, QIODevice::WriteOnly);
        ds << length;
        push(MT_BREAK, buf, cli);
    }

    void sftpOpenDir(QWoSshChannel *cli, const QStringList& paths, const QVariantMap& user) {
        QByteArray buf;
        QDataStream ds(&buf, QIODevice::WriteOnly);
        ds << paths << user;
        push(MT_FTP_OPENDIR, buf, cli);
    }

    void sftpMkDir(QWoSshChannel *cli, const QString& path, int mode, const QVariantMap& user) {
        QByteArray buf;
        QDataStream ds(&buf, QIODevice::WriteOnly);
        ds << path.toUtf8() << mode << user;
        push(MT_FTP_MKDIR, buf, cli);
    }

    void sftpMkPath(QWoSshChannel *cli, const QString& path, int mode, const QVariantMap& user) {
        QByteArray buf;
        QDataStream ds(&buf, QIODevice::WriteOnly);
        ds << path.toUtf8() << mode << user;
        push(MT_FTP_MKPATH, buf, cli);
    }

    void sftpRename(QWoSshChannel *cli, const QString& nameOld, const QString& nameNew, const QVariantMap& user) {
        QByteArray buf;
        QDataStream ds(&buf, QIODevice::WriteOnly);
        ds << nameOld.toUtf8() << nameNew.toUtf8() << user;
        push(MT_FTP_RENAME, buf, cli);
    }

    void sftpSymlink(QWoSshChannel *cli, const QString& target, const QString& dest, const QVariantMap& user) {
        QByteArray buf;
        QDataStream ds(&buf, QIODevice::WriteOnly);
        ds << target.toUtf8() << dest.toUtf8() << user;
        push(MT_FTP_SYMLINK, buf, cli);
    }


    void sftpChmod(QWoSshChannel *cli, const QString& path, int permission, bool subdirs, const QVariantMap& user) {
        QByteArray buf;
        QDataStream ds(&buf, QIODevice::WriteOnly);
        ds << path.toUtf8() << permission << subdirs << user;
        push(MT_FTP_CHMOD, buf, cli);
    }

    void sftpRmDir(QWoSshChannel *cli, const QString& path, const QVariantMap& user) {
        QByteArray buf;
        QDataStream ds(&buf, QIODevice::WriteOnly);
        ds << path.toUtf8() << user;
        push(MT_FTP_RMDIR, buf, cli);
    }

    void sftpUnlink(QWoSshChannel *cli, const QString &path, const QVariantMap& user) {
        QByteArray buf;
        QDataStream ds(&buf, QIODevice::WriteOnly);
        ds << path.toUtf8() << user;
        push(MT_FTP_UNLINK, buf, cli);
    }

    void sftpFileContent(QWoSshChannel *cli, const QString& remote, qint64 offset, qint64 maxSize, const QVariantMap& user) {
        QByteArray buf;
        QDataStream ds(&buf, QIODevice::WriteOnly);
        ds << remote.toUtf8() << offset << maxSize << user;
        push(MT_FTP_READ_FILE_CONTENT, buf, cli);
    }

    void sftpWriteFileContent(QWoSshChannel *cli, const QString& remote, const QByteArray& content, const QVariantMap& user) {
        QByteArray buf;
        QDataStream ds(&buf, QIODevice::WriteOnly);
        ds << remote.toUtf8() << content << user;
        push(MT_FTP_WRITE_FILE_CONTENT, buf, cli);
    }

    void sftpDownload(QWoSshChannel *cli, const QString& remote, const QString& local, int policy, const QVariantMap& user) {
        QByteArray buf;
        QDataStream ds(&buf, QIODevice::WriteOnly);
        ds << remote.toUtf8() << local.toUtf8() << policy << user;
        push(MT_FTP_DOWNLOAD, buf, cli);
    }

    void sftpUpload(QWoSshChannel *cli, const QString& local, const QString& remote, int policy, const QVariantMap& user) {
        QByteArray buf;
        QDataStream ds(&buf, QIODevice::WriteOnly);
        ds << local.toUtf8() << remote.toUtf8() << policy << user;
        push(MT_FTP_UPLOAD, buf, cli);
    }

    void sftpListFile(QWoSshChannel *cli, const QString& path, const QVariantMap& user) {
        QByteArray buf;
        QDataStream ds(&buf, QIODevice::WriteOnly);
        ds << path.toUtf8() << user;
        push(MT_FTP_LISTFILE, buf, cli);
    }

    void sftpFileInfo(QWoSshChannel *cli, const QString &path, const QVariantMap &user) {
        QByteArray buf;
        QDataStream ds(&buf, QIODevice::WriteOnly);
        ds << path.toUtf8() << user;
        push(MT_FTP_FILE_INFO, buf, cli);
    }

    void sftpStatFiles(QWoSshChannel *cli, const QString &remoteDir, const QStringList &names, const QVariantMap &user) {
        QByteArray buf;
        QDataStream ds(&buf, QIODevice::WriteOnly);
        QList<QByteArray> rawNames;
        rawNames.reserve(names.size());
        for(const QString &name : names) {
            rawNames.append(name.toUtf8());
        }
        ds << remoteDir.toUtf8() << rawNames << user;
        push(MT_FTP_STAT_FILES, buf, cli);
    }

    void internalUploadNext(QWoSshChannel *cli, const QVariantMap& user) {
        QByteArray buf;
        QDataStream ds(&buf, QIODevice::WriteOnly);
        ds << user;
        push(MT_FTP_UPLOADNEXT, buf, cli);
    }

    void internalListFileNext(QWoSshChannel *cli, const QByteArray& path, const QVariantMap& user) {
        QByteArray buf;
        QDataStream ds(&buf, QIODevice::WriteOnly);
        ds << path << user;
        push(MT_FTP_LISTFILENEXT, buf, cli);
    }

    void internalChmodFolderNext(QWoSshChannel *cli, const QByteArray& path, int permission, const QVariantMap& user) {
        QByteArray buf;
        QDataStream ds(&buf, QIODevice::WriteOnly);
        ds << path << permission << user;
        push(MT_FTP_CHMODNEXT, buf, cli);
    }
    void internalRemoveFileNext(QWoSshChannel *cli, const QByteArray& path, bool isDir, const QVariantMap& user) {
        QByteArray buf;
        QDataStream ds(&buf, QIODevice::WriteOnly);
        ds << path << isDir << user;
        push(MT_FTP_REMOVEFILENEXT, buf, cli);
    }

    void internalAsyncTaskNext(QWoSshChannel *cli, uchar type, const QByteArray &data) {
        push(type, data, cli);
    }

    void sftpAbort(QWoSshChannel *cli) {
        push(MT_FTP_ABORT, QByteArray(), cli);
    }

private:
    int channelAdd(QWoSshChannel *chn) {
        QMutexLocker locker(m_mtx);
        m_all.insert(ssh_channel(chn->channel()), chn);
        tmp.removeAll(chn);
        return m_all.count();
    }

    int channelRemove(QWoSshChannel *chn) {
        QMutexLocker locker(m_mtx);
        if(chn) {
            void *rawChn = chn->channel();
            if(rawChn != nullptr) {
                m_all.remove(ssh_channel(rawChn));
            }
            tmp.removeAll(chn);
        }
        return m_all.count();
    }

    bool channelValid(QWoSshChannel *chn) {
        ssh_channel rchn = ssh_channel(chn->channel());
        return rchn != nullptr && !(ssh_channel_is_eof(rchn) || ssh_channel_is_closed(rchn));
    }

    int channelCount() {
        QMutexLocker locker(m_mtx);
        return m_all.count();
    }

    int pendingChannelCount() {
        QMutexLocker locker(m_mtx);
        return m_all.count() + tmp.count();
    }

    void run() {
        if(m_session != nullptr) {
            m_sshFd.storeRelease(int(ssh_get_fd(m_session)));
        }
        int ret = running();
        m_sshFd.storeRelease(-1);
        removeAllChannel();
        qDebug() << "ret" << ret;
    }

    int running() {
        fd_set rfds;
#ifdef Q_OS_WIN
        u_long nbMode = 1;
        ioctlsocket(m_msgRead, FIONBIO, &nbMode);
#else
        int fl = fcntl(m_msgRead, F_GETFL, 0);
        if(fl >= 0) {
            fcntl(m_msgRead, F_SETFL, fl | O_NONBLOCK);
        }
#endif
        push(MT_WAITUP);
        bool hasMorePending = false;
        QElapsedTimer keepAliveTimer;
        keepAliveTimer.start();
        while(!m_stopFlag) {
            timeval tm = hasMorePending ? timeval{0, 0} : timeval{3, 0};
            std::vector<ssh_channel> in;
            {
                QMutexLocker locker(m_mtx);
                in.reserve(m_all.size() + 1);
                for(QMap<ssh_channel, QPointer<QWoSshChannel>>::iterator iter = m_all.begin(); iter != m_all.end(); iter++) {
                    in.push_back(iter.key());
                }
            }
            in.push_back(nullptr);
            std::vector<ssh_channel> out(in.size(), nullptr);
            FD_ZERO(&rfds);
            FD_SET(m_msgRead, &rfds);
            int fdmax = m_msgRead;
            int selRet = ssh_select(in.data(), out.data(), fdmax+1, &rfds, &tm);
            if(selRet == SSH_ERROR && !ssh_is_connected(m_session)) {
                return -1;
            }
            bool done = false;
            bool msgReady = false;
            if(FD_ISSET(m_msgRead, &rfds)) {
                done = true;
                msgReady = true;
                char drainBuf[256];
                bool peerClosed = false;
                while(true) {
                    int r = recv(m_msgRead, drainBuf, sizeof(drainBuf), 0);
                    if(r > 0) {
                        continue;
                    }
                    if(r == 0) {
                        peerClosed = true;
                    }else{
#ifdef Q_OS_WIN
                        if(WSAGetLastError() != WSAEWOULDBLOCK) {
                            peerClosed = true;
                        }
#else
                        if(errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) {
                            peerClosed = true;
                        }
#endif
                    }
                    break;
                }
                if(peerClosed) {
                    return -1;
                }
            }
            if(msgReady || hasMorePending) {
                done = true;
                hasMorePending = false;
                int asyncSteps = 0;
                struct MsgRequest msg;
                while(pop(&msg)) {
                    QWoSshChannel *chn = qobject_cast<QWoSshChannel*>(msg.other);
                    if(chn != nullptr) {
                        if(msg.type == MT_APPEND) {
                            if(chn->handleOpen(m_session)){
                                channelAdd(chn);
                            }else{
                                {
                                    QMutexLocker locker(m_mtx);
                                    tmp.removeAll(chn);
                                }
                                chn->handleClose(-2);
                            }
                        }else if(msg.type == MT_REMOVE){
                            channelRemove(chn);
                            chn->handleClose(0);
                        }else if(!chn->handleRequest(msg)) {
                            channelRemove(chn);
                            chn->handleClose(-3);
                        }
                    }else if(msg.type == MT_EXIT) {
                        return 0;
                    }
                    if(msg.type == MT_FTP_UPLOADNEXT || msg.type == MT_FTP_LISTFILENEXT
                       || msg.type == MT_FTP_CHMODNEXT || msg.type == MT_FTP_REMOVEFILENEXT) {
                        if(++asyncSteps >= 4) {
                            hasMorePending = true;
                            break;
                        }
                    }
                }
                if(!hasMorePending && pendingChannelCount() == 0) {
                    return 0;
                }
            }
            for(size_t i = 0; i < out.size() && out[i] != nullptr; i++) {
                done = true;
                QPointer<QWoSshChannel> chn;
                {
                    QMutexLocker locker(m_mtx);
                    chn = m_all.value(out[i]);
                    if(chn.isNull()) {
                        m_all.remove(out[i]);
                    }
                }
                if(chn.isNull()) {
                    continue;
                }else if(!chn->handleRead()) {
                    channelRemove(chn.data());
                    chn->handleClose(-1);
                }else{
                    if(!channelValid(chn.data())) {
                        channelRemove(chn.data());
                        chn->handleClose(-1);
                    }
                }
            }
            if(pendingChannelCount() == 0) {
                return 0;
            }
            if(done) {
                keepAliveTimer.restart();
            }else if(keepAliveTimer.elapsed() >= 30000) {
                // Use RFC 4253 SSH_MSG_IGNORE for client keepalive instead of server-side ssh_send_keepalive()
                // (which sends keepalive@openssh.com with want_reply=1 and causes OpenSSH to reply
                // SSH_MSG_REQUEST_FAILURE, polluting m_session->error).
                keepAliveTimer.restart();
                if(ssh_send_ignore(m_session, "") == SSH_ERROR && !ssh_is_connected(m_session)) {
                    return -1;
                }
            }
        }
        return 0;
    }
};

QWoSSHConnection::QWoSSHConnection(QObject *parent)
    : QThread(parent)
    , m_conn(nullptr)
    , m_listenSocket(0)
    , m_connectionState(-1)
{
    QObject::connect(this, SIGNAL(connectionFinished(bool)), this, SLOT(onConnectionFinished(bool)));
}

QWoSSHConnection::~QWoSSHConnection()
{
    stop();
    wait();
    if(m_conn && m_conn->isRunning()) {
        m_conn->stop();
        m_conn->wait();
    }
    for(int i = 0; i < m_proxys.length(); i++) {
        QSshProxyClient *cli = m_proxys.at(i);
        if(cli && cli->isRunning()) {
            cli->stop();
            cli->wait();
        }
    }
}

QString QWoSSHConnection::hostName() const
{
    if(m_conn == nullptr) {
        return "";
    }
    return m_conn->name();
}


void QWoSSHConnection::append(QWoSshChannel *cli)
{
    if(m_conn) {
        m_conn->append(cli);
    }
}

void QWoSSHConnection::remove(QWoSshChannel *cli)
{
    if(m_conn == nullptr) {
        return;
    }
    if(m_connectionState < 1) {
        m_conn->stop();
    }else{
        m_conn->remove(cli);
    }
}


bool QWoSSHConnection::start(const QString &host)
{
    if(hasRunning()) {
        return false;
    }
    if(!init(host)) {
        return false;
    }
    QThread::start();
    emit connectionStart();
    return true;
}

bool QWoSSHConnection::start(const HostInfo &hi)
{
    if(hasRunning()) {
        return false;
    }
    if(!init(hi)) {
        return false;
    }
    QThread::start();
    emit connectionStart();
    return true;
}

void QWoSSHConnection::stop()
{
    if(m_listenSocket > 0) {
        myclosesocket(socket_t(m_listenSocket));
        m_listenSocket = 0;
    }

    if(m_conn) {
        if(m_conn->isRunning()) {
            m_conn->stop();
        }else if(!isRunning()){
            m_conn->removeAllChannel();
        }
    }
    for(int i = 0; i < m_proxys.length(); i++) {
        QSshClient *cli = m_proxys[i];
        cli->stop();
    }
}

void QWoSSHConnection::setInputResult(const QString &pass)
{
    if(m_input) {
        m_input->setInputResult(pass);
        m_input = nullptr;
    }
}

void QWoSSHConnection::customWrite(QWoSshChannel *cli, const QByteArray &buf)
{
    if(m_conn) {
        m_conn->customWrite(cli, buf);
    }
}

void QWoSSHConnection::shellWrite(QWoSshChannel*cli, const QByteArray &buf)
{
    if(m_conn) {
        m_conn->shellWrite(cli, buf);
    }
}

void QWoSSHConnection::shellSize(QWoSshChannel*cli, int cols, int rows)
{
    if(m_conn) {
        m_conn->shellSize(cli, cols, rows);
    }
}

void QWoSSHConnection::shellSignal(QWoSshChannel *cli, const QByteArray &sig)
{
    if(m_conn) {
        m_conn->shellSignal(cli, sig);
    }
}

void QWoSSHConnection::shellBreak(QWoSshChannel *cli, int length)
{
    if(m_conn) {
        m_conn->shellBreak(cli, length);
    }
}

void QWoSSHConnection::sftpOpenDir(QWoSshChannel *cli, const QStringList &paths, const QVariantMap& user)
{
    if(m_conn) {
        m_conn->sftpOpenDir(cli, paths, user);
    }
}

void QWoSSHConnection::sftpMkDir(QWoSshChannel *cli, const QString &path, int mode, const QVariantMap& user)
{
    if(m_conn) {
        m_conn->sftpMkDir(cli, path, mode, user);
    }
}

void QWoSSHConnection::sftpMkPath(QWoSshChannel *cli, const QString &path, int mode, const QVariantMap& user)
{
    if(m_conn) {
        m_conn->sftpMkPath(cli, path, mode, user);
    }
}

void QWoSSHConnection::sftpRename(QWoSshChannel *cli, const QString& nameOld, const QString& nameNew, const QVariantMap& user)
{
    if(m_conn) {
        m_conn->sftpRename(cli, nameOld, nameNew, user);
    }
}

void QWoSSHConnection::sftpSymlink(QWoSshChannel *cli, const QString &target, const QString &dest, const QVariantMap &user)
{
    if(m_conn) {
        m_conn->sftpSymlink(cli, target, dest, user);
    }
}

void QWoSSHConnection::sftpChmod(QWoSshChannel *cli, const QString &path, int permission, bool subdirs, const QVariantMap &user)
{
    if(m_conn) {
        m_conn->sftpChmod(cli, path, permission, subdirs, user);
    }
}

void QWoSSHConnection::sftpRmDir(QWoSshChannel *cli, const QString &path, const QVariantMap& user)
{
    if(m_conn) {
        m_conn->sftpRmDir(cli, path, user);
    }
}

void QWoSSHConnection::sftpUnlink(QWoSshChannel *cli, const QString &path, const QVariantMap& user)
{
    if(m_conn) {
        m_conn->sftpUnlink(cli, path, user);
    }
}

void QWoSSHConnection::sftpFileContent(QWoSshChannel *cli, const QString &remote, qint64 offset, qint64 maxSize, const QVariantMap &user)
{
    if(m_conn) {
        m_conn->sftpFileContent(cli, remote, offset, maxSize, user);
    }
}

void QWoSSHConnection::sftpWriteFileContent(QWoSshChannel *cli, const QString &remote, const QByteArray &content, const QVariantMap &user)
{
    if(m_conn) {
        m_conn->sftpWriteFileContent(cli, remote, content, user);
    }
}

void QWoSSHConnection::sftpDownload(QWoSshChannel *cli, const QString &remote, const QString &local, int policy, const QVariantMap& user)
{
    if(m_conn) {
        m_conn->sftpDownload(cli, remote, local, policy, user);
    }
}

void QWoSSHConnection::sftpUpload(QWoSshChannel *cli, const QString &local, const QString &remote, int policy, const QVariantMap& user)
{
    if(m_conn) {
        m_conn->sftpUpload(cli, local, remote, policy, user);
    }
}

void QWoSSHConnection::sftpListFile(QWoSshChannel *cli, const QString &path, const QVariantMap& user)
{
    if(m_conn) {
        m_conn->sftpListFile(cli, path, user);
    }
}

void QWoSSHConnection::sftpFileInfo(QWoSshChannel *cli, const QString &path, const QVariantMap &user)
{
    if(m_conn) {
        m_conn->sftpFileInfo(cli, path, user);
    }
}

void QWoSSHConnection::sftpStatFiles(QWoSshChannel *cli, const QString &remoteDir, const QStringList &names, const QVariantMap &user)
{
    if(m_conn) {
        m_conn->sftpStatFiles(cli, remoteDir, names, user);
    }
}

void QWoSSHConnection::sftpAbort(QWoSshChannel *cli)
{
    if(m_conn) {
        m_conn->sftpAbort(cli);
    }
}

void QWoSSHConnection::internalUploadNext(QWoSshChannel *cli, const QVariantMap& user)
{
    if(m_conn) {
        m_conn->internalUploadNext(cli, user);
    }
}

void QWoSSHConnection::internalListFileNext(QWoSshChannel *cli, const QByteArray& path, const QVariantMap &user)
{
    if(m_conn) {
        m_conn->internalListFileNext(cli, path, user);
    }
}

void QWoSSHConnection::internalChmodFolderNext(QWoSshChannel *cli, const QByteArray &path, int permission, const QVariantMap &user)
{
    if(m_conn) {
        m_conn->internalChmodFolderNext(cli, path, permission, user);
    }
}

void QWoSSHConnection::internalRemoveFileNext(QWoSshChannel *cli, const QByteArray &path, bool isDir, const QVariantMap &user)
{
    if(m_conn) {
        m_conn->internalRemoveFileNext(cli, path, isDir, user);
    }
}

void QWoSSHConnection::internalAsyncTaskNext(QWoSshChannel *cli, uchar type, const QByteArray &data)
{
    if(m_conn) {
        m_conn->internalAsyncTaskNext(cli, type, data);
    }
}

void QWoSSHConnection::onInputArrived(const QString &host, const QString &prompt, bool show)
{
    QSshClient *cli = qobject_cast<QSshClient*>(sender());
    m_input = cli;
    emit inputArrived(host, prompt, show);
}

void QWoSSHConnection::onFinished()
{
    QSshClient *cli = qobject_cast<QSshClient*>(sender());
    if(cli) {
        int code = cli->exitCode();
        emit finishArrived(code);
    }
}

void QWoSSHConnection::onConnectionFinished(bool ok)
{
    m_connectionState = ok ? 1 : 0;
    if(!ok) {
        emit finishArrived(-1);
    }
}

bool QWoSSHConnection::hasRunning()
{
    if(isRunning()) {
        return true;
    }
    if(m_conn && m_conn->isRunning()) {
        return true;
    }
    for(int i = 0; i < m_proxys.length(); i++) {
        QSshClient *cli = m_proxys.at(i);
        if(cli->isRunning()) {
            return true;
        }
    }
    return false;
}

static QSshClient::TargetInfo qsshToTarget(const HostInfo &hi, bool forw)
{
    QSshClient::TargetInfo ti;
    ti.forward = forw;
    ti.name = hi.name;
    ti.host = hi.host;
    ti.port = ushort(hi.port);
    ti.user = hi.user;
    ti.password = hi.password;
    ti.identityFileContent = hi.identityContent.toUtf8();
    return ti;
}

bool QWoSSHConnection::init(const QString &host)
{
    // it's danger to remove the follow line for mult thread.
    static bool initSshAgent = QWoLocalSshAgentServer::instance();
    QList<HostInfo> his = QWoSshConf::instance()->proxyJumpers(host);
    if(his.isEmpty()) {
        return false;
    }
    if(m_listenSocket > 0) {
        myclosesocket(socket_t(m_listenSocket));
    }
    m_listenSocket = 0;
    m_listenPort = 0;
    socket_t server = socket(PF_INET, SOCK_STREAM, IPPROTO_TCP);
    ushort port = QWoUtils::listenLocal(server, 20327);
    if(port == 0) {
        myclosesocket(server);
        return false;
    }
    if(his.length() * 2 >= 10) {
        myclosesocket(server);
        return false;
    }
    m_listenSocket = int(server);
    m_listenPort = port;
    const HostInfo &hi = his.takeFirst();
    QSshClient::TargetInfo ti = qsshToTarget(hi, !his.isEmpty());
    m_conn = new QSshMultClient(ti, this);
    if(!m_conn->init(m_listenSocket, m_listenPort)) {
        return false;
    }
    for(int i = 0; i < his.length(); i++) {
        const HostInfo& hi = his[i];
        QSshClient::TargetInfo ti = qsshToTarget(hi, i < his.length() - 1);
        QSshProxyClient *cli = new QPowerProxyClient(ti, this);
        if(!cli->init(m_listenSocket, m_listenPort)) {
            return false;
        }
        QObject::connect(cli, SIGNAL(finished()), this, SLOT(onFinished()));
        QObject::connect(cli, SIGNAL(errorArrived(QString,QVariantMap)), this, SIGNAL(errorArrived(QString,QVariantMap)));
        QObject::connect(cli, SIGNAL(passwordArrived(QString,QByteArray)), this, SIGNAL(passwordArrived(QString,QByteArray)));
        QObject::connect(cli, SIGNAL(inputArrived(QString,QString,bool)), this, SLOT(onInputArrived(QString,QString,bool)));
        m_proxys.append(cli);
    }
    QObject::connect(m_conn, SIGNAL(finished()), this, SLOT(onFinished()));
    QObject::connect(m_conn, SIGNAL(errorArrived(QString,QVariantMap)), this, SIGNAL(errorArrived(QString,QVariantMap)));
    QObject::connect(m_conn, SIGNAL(passwordArrived(QString,QByteArray)), this, SIGNAL(passwordArrived(QString,QByteArray)));
    QObject::connect(m_conn, SIGNAL(inputArrived(QString,QString,bool)), this, SLOT(onInputArrived(QString,QString,bool)));
    return true;
}

bool QWoSSHConnection::init(const HostInfo &hi)
{
    if(m_listenSocket > 0) {
        myclosesocket(socket_t(m_listenSocket));
    }
    m_listenSocket = 0;
    m_listenPort = 0;
    socket_t server = socket(PF_INET, SOCK_STREAM, IPPROTO_TCP);
    ushort port = QWoUtils::listenLocal(server, 20327);
    if(port == 0) {
        myclosesocket(server);
        return false;
    }
    m_listenSocket = int(server);
    m_listenPort = port;
    QSshClient::TargetInfo ti = qsshToTarget(hi, false);
    m_conn = new QSshMultClient(ti, this);
    if(!m_conn->init(m_listenSocket, m_listenPort)) {
        return false;
    }
    QObject::connect(m_conn, SIGNAL(finished()), this, SLOT(onFinished()));
    QObject::connect(m_conn, SIGNAL(errorArrived(QString,QVariantMap)), this, SIGNAL(errorArrived(QString,QVariantMap)));
    QObject::connect(m_conn, SIGNAL(passwordArrived(QString,QByteArray)), this, SIGNAL(passwordArrived(QString,QByteArray)));
    QObject::connect(m_conn, SIGNAL(inputArrived(QString,QString,bool)), this, SLOT(onInputArrived(QString,QString,bool)));
    return true;
}

void QWoSSHConnection::run()
{
    bool ok = running();
    if(!ok) {
        m_conn->removeAllChannel();
    }
    emit connectionFinished(ok);
}

bool QWoSSHConnection::running()
{
    if(m_proxys.length() > 0) {
        if(!connectToProxy(0, m_conn->host(), m_conn->port())){
            return false;
        }
    }
    if(!m_conn->setupConnection()) {
        return false;
    }

    if(!m_conn->open()) {
        return false;
    }

    m_conn->start();
    return true;
}

bool QWoSSHConnection::connectToProxy(int i, const QString &host, ushort port)
{
    if(i + 1 < m_proxys.length()) {
        QSshProxyClient *cli = m_proxys.at(i);
        if(!connectToProxy(i+1, cli->host(), cli->port())) {
            return false;
        }
    }
    QSshProxyClient *cli = m_proxys[i];
    if(!cli->setupConnection()) {
        return false;
    }
    if(!cli->openFoward(host, port)) {
        return false;
    }
    cli->start();
    return true;
}

QWoSshChannel::QWoSshChannel(QObject *parent)
    : QObject(parent)
    , m_lastCommandExitStatus(-1)
    , m_closeState(ChannelRunning)
    , m_channelStopping(0)
    , m_abortFlag(0)
    , m_abortGen(0)
{
}

QWoSshChannel::~QWoSshChannel()
{
}

void QWoSshChannel::onWorkerCloseCompleted(int code)
{
    // Runs on the object's owner (GUI) thread after the worker thread has finished its final access.
    m_closeState.storeRelease(ChannelClosed);
    emit finishArrived(code);
}

bool QWoSshChannel::start(const QString &host, int gid)
{
    m_closeState.storeRelease(ChannelRunning);
    m_channelStopping.storeRelease(0);
    m_abortFlag.storeRelease(0);
    m_host = host;
    QWoSshFactory *factory = QWoSshFactory::instance();
    bool ct = false;
    m_conn = factory->get(gid, &ct);
    if(ct) {
        QObject::connect(m_conn, SIGNAL(errorArrived(QString,QVariantMap)), this, SIGNAL(errorArrived(QString,QVariantMap)));
        QObject::connect(m_conn, SIGNAL(passwordArrived(QString,QByteArray)), this, SIGNAL(passwordArrived(QString,QByteArray)));
        QObject::connect(m_conn, SIGNAL(inputArrived(QString,QString,bool)), this, SIGNAL(inputArrived(QString,QString,bool)));
        QObject::connect(m_conn, SIGNAL(connectionStart()), this, SIGNAL(connectionStart()));
        QObject::connect(m_conn, SIGNAL(connectionFinished(bool)), this, SIGNAL(connectionFinished(bool)));
        if(!m_conn->start(host)) {
            return false;
        }
    }else{
        QObject::connect(m_conn, SIGNAL(connectionStart()), this, SIGNAL(connectionStart()));
        QObject::connect(m_conn, SIGNAL(connectionFinished(bool)), this, SIGNAL(connectionFinished(bool)));
    }
    init();
    m_conn->append(this);
    return true;
}

bool QWoSshChannel::start(const HostInfo &hi, int gid)
{
    m_closeState.storeRelease(ChannelRunning);
    m_channelStopping.storeRelease(0);
    m_abortFlag.storeRelease(0);
    m_host = hi.name;
    QWoSshFactory *factory = QWoSshFactory::instance();
    bool ct = false;
    m_conn = factory->get(gid, &ct);
    if(ct) {
        QObject::connect(m_conn, SIGNAL(errorArrived(QString,QVariantMap)), this, SIGNAL(errorArrived(QString,QVariantMap)));
        QObject::connect(m_conn, SIGNAL(passwordArrived(QString,QByteArray)), this, SIGNAL(passwordArrived(QString,QByteArray)));
        QObject::connect(m_conn, SIGNAL(inputArrived(QString,QString,bool)), this, SIGNAL(inputArrived(QString,QString,bool)));
        QObject::connect(m_conn, SIGNAL(connectionStart()), this, SIGNAL(connectionStart()));
        QObject::connect(m_conn, SIGNAL(connectionFinished(bool)), this, SIGNAL(connectionFinished(bool)));
        if(!m_conn->start(hi)) {
            return false;
        }
    }else{
        QObject::connect(m_conn, SIGNAL(connectionStart()), this, SIGNAL(connectionStart()));
        QObject::connect(m_conn, SIGNAL(connectionFinished(bool)), this, SIGNAL(connectionFinished(bool)));
    }
    initFromHostInfo(hi);
    m_conn->append(this);
    return true;
}

void QWoSshChannel::stop()
{
    m_channelStopping.storeRelease(1);
    m_abortFlag.storeRelease(1);
    if(m_conn){
        m_conn->remove(this);
    }else{
        m_closeState.storeRelease(ChannelClosed);
        emit finishArrived(-1);
    }
}

void QWoSshChannel::setInputResult(const QString &pass)
{
    if(m_conn) {
        m_conn->setInputResult(pass);
    }
}

bool QWoSshChannel::hasRunning()
{
    // ChannelClosing means worker cleanup or the queued onWorkerCloseCompleted() handoff is still in flight;
    // keep returning true so release() waits for finishArrived() on the GUI thread before deleteLater().
    const int st = m_closeState.loadAcquire();
    if(st == ChannelClosing) {
        return true;
    }
    if(st == ChannelClosed) {
        return false;
    }
    if(m_conn) {
        return m_conn->hasRunning();
    }
    return false;
}

int QWoSshChannel::lastCommandExitCode()
{
    return m_lastCommandExitStatus;
}

QWoSSHConnection *QWoSshChannel::connection()
{
    return m_conn;
}

QWoSshShell::QWoSshShell(QObject *parent)
    : QWoSshChannel(parent)
{
    m_cacheCount = 0;
    QObject::connect(this, SIGNAL(internalDataArrived(QByteArray)), this, SLOT(onInternalDataArrived(QByteArray)));
}

QWoSshShell::~QWoSshShell()
{

}


void QWoSshShell::write(const QByteArray &buf)
{
    if(m_conn) {
        m_conn->shellWrite(this, buf);
    }
}

void QWoSshShell::updateSize(int cols, int rows)
{
    if(m_conn) {
        m_conn->shellSize(this, cols, rows);
    }
}

void QWoSshShell::sendBreak(int length)
{
    if(m_conn) {
        m_conn->shellBreak(this, length);
    }
}

void QWoSshShell::sendSignal(const QByteArray &sig)
{
    if(m_conn) {
        m_conn->shellSignal(this, sig);
    }
}

#define MAX_CACHE   (30)
void QWoSshShell::emitSendData(const QByteArray &buf)
{
    m_cacheCount++;
    if(m_cacheCount > MAX_CACHE) {
        int cnt = m_cacheCount / MAX_CACHE;
        if(cnt < 10){
            QThread::msleep(cnt * 5);
        }else if(cnt < 30) {
            QThread::msleep(cnt * 10);
        }else if(cnt < 60) {
            QThread::msleep(cnt * 20);
        }else{
            QThread::msleep(cnt * 30);
        }
    }
#if 0
    qDebug() << "emitCount:" << m_cacheCount;
#endif
    emit internalDataArrived(buf);
}

void QWoSshShell::onInternalDataArrived(const QByteArray &buf)
{
    m_cacheCount--;
    emit dataArrived(buf);
}

void QWoSshShell::setTerminalType(const QString &termType)
{
    m_termType = WoTerminalType::sanitize(termType, QString::fromLatin1(DEFAULT_TERMINAL_TYPE)).toLatin1();
}

QByteArray QWoSshShell::terminalType() const
{
    return m_termType.isEmpty() ? QByteArray(DEFAULT_TERMINAL_TYPE) : m_termType;
}

void QWoSshShell::init()
{
    if(m_termType.isEmpty()) {
        QVariantMap sessionCfg;
        if(!m_host.isEmpty()) {
            const HostInfo hi = QWoSshConf::instance()->find(m_host);
            if(hi.isValid()) {
                sessionCfg = hi.configure(hi.type);
            }
        }
        const QString resolved = WoTerminalType::resolve(
            sessionCfg, QWoSetting::ttyDefault(), QString::fromLatin1(DEFAULT_TERMINAL_TYPE));
        m_termType = resolved.toLatin1();
    }
}

void QWoSshShell::initFromHostInfo(const HostInfo &hi)
{
    if(m_termType.isEmpty()) {
        const QString resolved = WoTerminalType::resolve(
            hi.configure(hi.type), QWoSetting::ttyDefault(), QString::fromLatin1(DEFAULT_TERMINAL_TYPE));
        m_termType = resolved.toLatin1();
    }
}

QWoSshFtp::QWoSshFtp(QObject *parent)
    : QWoSshChannel(parent)
{
}

QWoSshFtp::~QWoSshFtp()
{

}

void QWoSshFtp::setLogFile(const QString &logFile)
{

}

void QWoSshFtp::openDir(const QStringList &paths, const QVariantMap &user)
{
    if(paths.isEmpty()) {
        return;
    }
    if(m_conn) {
        m_conn->sftpOpenDir(this, paths, user);
    }
}

void QWoSshFtp::openDir(const QString &path, const QVariantMap& user)
{
    QStringList paths;
    paths.append(path);
    openDir(paths, user);
}

void QWoSshFtp::mkDir(const QString &path, int mode, const QVariantMap& user)
{
    QString tmp = QDir::cleanPath(path);
    if(m_conn) {
        m_conn->sftpMkDir(this, tmp, mode, user);
    }
}

void QWoSshFtp::mkPath(const QString &path, int mode, const QVariantMap &user)
{
    QString tmp = QDir::cleanPath(path);
    if(m_conn) {
        m_conn->sftpMkPath(this, tmp, mode, user);
    }
}

void QWoSshFtp::rename(QString &nameOld, const QString &nameNew, const QVariantMap &user)
{
    if(m_conn) {
        m_conn->sftpRename(this, nameOld, nameNew, user);
    }
}

void QWoSshFtp::symlink(QString &target, const QString &dest, const QVariantMap &user)
{
    if(m_conn) {
        m_conn->sftpSymlink(this, target, dest, user);
    }
}

void QWoSshFtp::chmod(const QString &path, int permission, bool subdirs, const QVariantMap &user)
{
    QString tmp = QDir::cleanPath(path);
    if(m_conn) {
        m_conn->sftpChmod(this, tmp, permission, subdirs, user);
    }
}

void QWoSshFtp::rmDir(const QString &path, const QVariantMap& user)
{
    QString tmp = QDir::cleanPath(path);
    if(m_conn) {
        m_conn->sftpRmDir(this, tmp, user);
    }
}

void QWoSshFtp::unlink(const QString &path, const QVariantMap& user)
{
    QString tmp = QDir::cleanPath(path);
    if(m_conn) {
        m_conn->sftpUnlink(this, tmp, user);
    }
}

void QWoSshFtp::fileInfo(const QString &path, const QVariantMap &user)
{
    QString tmp = QDir::cleanPath(path);
    if(m_conn) {
        m_conn->sftpFileInfo(this, tmp, user);
    }
}

void QWoSshFtp::statFiles(const QString &remoteDir, const QStringList &names, const QVariantMap &user)
{
    QString tmp = QDir::cleanPath(remoteDir);
    if(m_conn) {
        m_conn->sftpStatFiles(this, tmp, names, user);
    }
}

void QWoSshFtp::fileContent(const QString &remote, qint64 offset, qint64 maxSize, const QVariantMap &user)
{
    if(m_conn) {
        m_conn->sftpFileContent(this, remote, offset, maxSize, user);
    }
}

void QWoSshFtp::writeFileContent(const QString &remote, const QByteArray &content, const QVariantMap &user)
{
    if(m_conn) {
        m_conn->sftpWriteFileContent(this, remote, content, user);
    }
}

void QWoSshFtp::download(const QString &remote, const QString &local, TransferPolicy policy, const QVariantMap& user)
{
    QString path = local;
    if(local.startsWith("file://")) {
        QUrl url(local);
        path = url.toLocalFile();
    }
    if(m_conn) {
        m_conn->sftpDownload(this, remote, path, policy, user);
    }
}

void QWoSshFtp::upload(const QString &local, const QString &remote, TransferPolicy policy, const QVariantMap& user)
{
    QString path = local;
    if(local.startsWith("file://")) {
        QUrl url(local);
        path = url.toLocalFile();
    }
    if(m_conn) {
        QVariantMap meta = user;
        meta.insert("_abortGen", m_abortGen.loadAcquire());
        m_conn->sftpUpload(this, path, remote, policy, meta);
    }
}

void QWoSshFtp::listFile(const QString &path, const QVariantMap& user)
{
    if(m_conn) {
        m_conn->sftpListFile(this, path, user);
    }
}

void QWoSshFtp::abort()
{
    // Increment generation & set atomic flag immediately on caller thread so both in-flight handshakes
    // and already-queued upload tasks are cancelled without affecting future tasks started after abort().
    m_abortGen.fetchAndAddOrdered(1);
    m_abortFlag.storeRelease(1);
    if(m_conn) {
        m_conn->sftpAbort(this);
    }
}

//suid, sgid, sticky_bit | user_read, user_write, user_execute | group_read, group_write, group_execute | others_read, others_write, others_execute
#define FILE_PERMISSION_SUID            (1 << 11)
#define FILE_PERMISSION_SGID            (1 << 10)
#define FILE_PERMISSION_STICKY_BIT      (1 << 9)
#define FILE_PERMISSION_USER_READ       (1 << 8)
#define FILE_PERMISSION_USER_WRITE      (1 << 7)
#define FILE_PERMISSION_USER_EXECUTE    (1 << 6)
#define FILE_PERMISSION_GROUP_READ      (1 << 5)
#define FILE_PERMISSION_GROUP_WRITE     (1 << 4)
#define FILE_PERMISSION_GROUP_EXECUTE   (1 << 3)
#define FILE_PERMISSION_OTHER_READ      (1 << 2)
#define FILE_PERMISSION_OTHER_WRITE     (1 << 1)
#define FILE_PERMISSION_OTHER_EXECUTE   (1)
QByteArray QWoSshFtp::filePermissionToText(int type, int flag)
{
    QByteArray buf;
    switch (type) {
    case SSH_FILEXFER_TYPE_REGULAR:
        buf.append('-');
        break;
    case SSH_FILEXFER_TYPE_DIRECTORY:
        buf.append('d');
        break;
    case SSH_FILEXFER_TYPE_SYMLINK:
        buf.append('l');
        break;
    default:
        //buf.append('0'+type);
        buf.append('-');
        break;
    }
    buf.append(flag&FILE_PERMISSION_USER_READ ? 'r':'-');
    buf.append(flag&FILE_PERMISSION_USER_WRITE ? 'w':'-');
    buf.append(flag&FILE_PERMISSION_USER_EXECUTE ? 'x':'-');
    buf.append(flag&FILE_PERMISSION_GROUP_READ ? 'r':'-');
    buf.append(flag&FILE_PERMISSION_GROUP_WRITE ? 'w':'-');
    buf.append(flag&FILE_PERMISSION_GROUP_EXECUTE ? 'x':'-');
    buf.append(flag&FILE_PERMISSION_OTHER_READ ? 'r':'-');
    buf.append(flag&FILE_PERMISSION_OTHER_WRITE ? 'w':'-');
    buf.append(flag&FILE_PERMISSION_OTHER_EXECUTE ? 'x':'-');
    return buf;
}


void QWoSshFtp::init()
{
}


QWoSshFactory::QWoSshFactory(QObject *parent)
    : QObject(parent)
{
    QObject::connect(QCoreApplication::instance(), SIGNAL(lastWindowClosed()), this, SLOT(onAboutToQuit()));
}

QWoSshFactory::~QWoSshFactory()
{

}

QWoSshFactory *QWoSshFactory::instance()
{
    static QPointer<QWoSshFactory> factory = new QWoSshFactory();
    return factory;
}

QWoSshShell *QWoSshFactory::createShell(bool cmd)
{
    return new QWoPowerShell(cmd, this);
}

QWoSshFtp *QWoSshFactory::createSftp()
{
    return new QWoPowerSftp(this);
}

void QWoSshFactory::release(QWoSshChannel *obj)
{
    if(obj == nullptr || m_dels.contains(obj)) {
        return;
    }
    //QObject *parent = obj->parent();
    if(obj->parent() != this) {
        obj->setParent(this);
    }
    //QObject *parent2 = obj->parent();
    //qDebug() << "SshFactory::release" << qint64(parent) << qint64(parent2) << qint64(this);
    obj->disconnect();
    QObject::connect(obj, SIGNAL(finishArrived(int)), this, SLOT(onChannelFinishArrived(int)));
    if(!obj->hasRunning()) {
        obj->deleteLater();
        return;
    }
    obj->stop();
    m_dels.append(obj);
}

QWoSSHConnection *QWoSshFactory::get(int gid, bool *pcreated)
{
    QWoSSHConnection *conn = m_objs.value(gid);
    *pcreated = false;
    if(conn == nullptr) {
        *pcreated = true;
        conn = new QWoSSHConnection(this);
        QObject::connect(conn, SIGNAL(finishArrived(int)), this, SLOT(onConnectionFinishArrived(int)));
        m_objs.insert(gid, conn);
    }
    return conn;
}

int QWoSshFactory::groudId(const QString &name)
{
    for(auto it = m_objs.begin(); it != m_objs.end(); it++) {
        int id = it.key();
        QWoSSHConnection *conn = it.value();
        if(conn == nullptr) {
            continue;
        }
        QString nameHit = conn->hostName();
        if(nameHit == name) {
            return id;
        }
    }
    return -1;
}

void QWoSshFactory::onChannelFinishArrived(int)
{
    QWoSshChannel *chn = qobject_cast<QWoSshChannel*>(sender());
    for(int i = 0; i < m_dels.length(); i++) {
        if(m_dels.at(i) == chn) {
            m_dels.removeAt(i);
            chn->deleteLater();
            return;
        }
    }
}

void QWoSshFactory::scheduleConnectionDelete(QWoSSHConnection *conn)
{
    if(conn == nullptr) {
        return;
    }
    conn->stop();
    if(!conn->hasRunning()) {
        conn->deleteLater();
        return;
    }
    if(!m_pendingDeleteConns.contains(conn)) {
        m_pendingDeleteConns.append(conn);
    }
    QTimer::singleShot(150, this, SLOT(onRetryDeleteConnections()));
}

void QWoSshFactory::onRetryDeleteConnections()
{
    for(int i = m_pendingDeleteConns.size() - 1; i >= 0; --i) {
        QWoSSHConnection *conn = m_pendingDeleteConns.at(i);
        if(conn == nullptr) {
            m_pendingDeleteConns.removeAt(i);
            continue;
        }
        if(!conn->hasRunning()) {
            m_pendingDeleteConns.removeAt(i);
            conn->deleteLater();
        }
    }
    if(!m_pendingDeleteConns.isEmpty()) {
        QTimer::singleShot(150, this, SLOT(onRetryDeleteConnections()));
    }
}

void QWoSshFactory::onConnectionFinishArrived(int)
{
    QWoSSHConnection *conn = qobject_cast<QWoSSHConnection*>(sender());
    if(conn == nullptr) {
        return;
    }
    for(QMap<int, QPointer<QWoSSHConnection>>::iterator iter = m_objs.begin(); iter != m_objs.end(); iter++) {
        if(iter.value() == conn) {
            m_objs.erase(iter);
            scheduleConnectionDelete(conn);
            return;
        }
    }
}

void QWoSshFactory::onAboutToQuit()
{
//    for(QList<QPointer<QWoSSHConnection>>::iterator iter = m_dels.begin(); iter != m_dels.end(); ) {
//        QWoSSHConnection *obj = *iter;
//        if(obj == nullptr) {
//            iter = m_dels.erase(iter);
//            continue;
//        }
//        obj->killAll();
//    }
}

void QWoSshFactory::cleanup()
{
//    for(QList<QPointer<QWoSSHConnection>>::iterator iter = m_dels.begin(); iter != m_dels.end(); ) {
//        QWoSSHConnection *obj = *iter;
//        if(obj == nullptr) {
//            iter = m_dels.erase(iter);
//            continue;
//        }
//        if(!obj->hasRunning()) {
//            obj->deleteLater();
//            iter = m_dels.erase(iter);
//            continue;
//        }
//        obj->stop();
//        iter++;
//    }
}
