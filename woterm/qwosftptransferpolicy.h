#pragma once

#include "qwossh.h"

#include <QFile>
#include <QVariantMap>

namespace SftpTransferPolicy {

inline QWoSshFtp::TransferPolicy filePolicy(bool append, bool allowOverwrite)
{
    if(append) {
        return QWoSshFtp::TP_Append;
    }
    return allowOverwrite ? QWoSshFtp::TP_Override : QWoSshFtp::TP_CreateExclusive;
}

inline bool openDownloadTarget(QFile &file, int policy)
{
    if(policy == QWoSshFtp::TP_Append) {
        return file.open(QFile::WriteOnly | QFile::Append);
    }
    if(policy == QWoSshFtp::TP_Override && file.exists() && !file.remove()) {
        return false;
    }
    return file.open(QFile::WriteOnly | QFile::NewOnly);
}

inline void recordDownloadOpen(QVariantMap &task, const QVariantMap &progress)
{
    // The first 0% event precedes the local open. A failed exclusive create
    // must remain exclusive on retry, even if the destination now exists.
    if(progress.value("downloadOpened").toBool()
            && task.value("command") == "download"
            && task.value("taskId") == progress.value("taskId")
            && task.value("local") == progress.value("local")
            && task.value("remote") == progress.value("remote")) {
        task.insert("append", true);
        task.insert("allowOverwrite", false);
    }
}

} // namespace SftpTransferPolicy
