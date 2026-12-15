/*******************************************************************************************
*
* Open-source SFTP upload conflict resolution policy for FOSTerm (derived from WoTerm).
* Licensed under the Apache License, Version 2.0.
*
*******************************************************************************************/

#pragma once

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <functional>

struct SftpUploadCandidate
{
    QString localPath;
    QString fileName;
    bool isDir = false;
    qint64 size = 0;
    QDateTime modified;
};

struct SftpRemoteEntry
{
    bool exists = false;
    bool isDir = false;
    bool isLink = false;
    qint64 size = 0;
    QDateTime modified;
};

enum class SftpConflictAction
{
    Overwrite = 0,
    Skip = 1,
    Cancel = 2
};

struct SftpConflictChoice
{
    SftpConflictAction action = SftpConflictAction::Cancel;
    bool applyToAll = false;
};

struct SftpPlannedUpload
{
    QString localPath;
    QString remotePath;
    bool isDir = false;
    bool isAppend = false;
    bool allowOverwrite = false;
};

struct SftpUploadPlanResult
{
    bool cancelled = false;
    int skippedCount = 0;
    int overwrittenCount = 0;
    QList<SftpPlannedUpload> tasks;
};

namespace SftpUploadPolicy {

inline QString joinRemotePath(const QString &remoteDir, const QString &fileName)
{
    if(remoteDir == QStringLiteral("/")) {
        return QStringLiteral("/") + fileName;
    }
    return QDir::cleanPath(remoteDir + QStringLiteral("/") + fileName);
}

inline QString formatByteSize(qint64 bytes)
{
    if(bytes < 0) {
        return QStringLiteral("-");
    }
    if(bytes < 1024) {
        return QString::number(bytes) + QStringLiteral(" B");
    }
    const double kb = bytes / 1024.0;
    if(kb < 1024.0) {
        return QString::number(kb, 'f', kb < 10.0 ? 2 : 1) + QStringLiteral(" KB");
    }
    const double mb = kb / 1024.0;
    if(mb < 1024.0) {
        return QString::number(mb, 'f', mb < 10.0 ? 2 : 1) + QStringLiteral(" MB");
    }
    const double gb = mb / 1024.0;
    return QString::number(gb, 'f', 2) + QStringLiteral(" GB");
}

inline QList<QFileInfo> collectDropFileInfos(const QList<QUrl> &urls)
{
    QList<QFileInfo> result;
    QSet<QString> seen;
    for(const QUrl &url : urls) {
        if(!url.isLocalFile()) {
            continue;
        }
        QString localPath = url.toLocalFile();
        if(localPath.isEmpty()) {
            continue;
        }
        QFileInfo fi(localPath);
        if(!fi.exists()) {
            continue;
        }
        QString name = fi.fileName();
        if(name.isEmpty() || name == QStringLiteral(".") || name == QStringLiteral("..")) {
            continue;
        }
        QString canonical = QDir::cleanPath(fi.absoluteFilePath());
        if(seen.contains(canonical)) {
            continue;
        }
        seen.insert(canonical);
        result.append(fi);
    }
    return result;
}

inline SftpUploadPlanResult resolveUploadBatch(
    const QString &remoteDir,
    const QList<SftpUploadCandidate> &candidates,
    const QHash<QString, SftpRemoteEntry> &remoteEntries,
    const std::function<SftpConflictChoice(const SftpUploadCandidate &, const SftpRemoteEntry &, int remainingConflicts)> &promptFn)
{
    SftpUploadPlanResult result;
    if(remoteDir.isEmpty() || candidates.isEmpty()) {
        return result;
    }

    QHash<QString, SftpRemoteEntry> effectiveEntries;
    QSet<QString> originallyOnServer;
    for(auto it = remoteEntries.constBegin(); it != remoteEntries.constEnd(); ++it) {
        if(it.value().exists) {
            const QString rp = joinRemotePath(remoteDir, it.key());
            effectiveEntries.insert(rp, it.value());
            originallyOnServer.insert(rp);
        }
    }

    int remainingConflicts = 0;
    {
        QSet<QString> projectedPaths = originallyOnServer;
        for(const SftpUploadCandidate &cand : candidates) {
            const QString rp = joinRemotePath(remoteDir, cand.fileName);
            if(projectedPaths.contains(rp)) {
                remainingConflicts++;
            }else{
                projectedPaths.insert(rp);
            }
        }
    }

    bool hasApplyAll = false;
    SftpConflictAction applyAllAction = SftpConflictAction::Skip;

    for(const SftpUploadCandidate &cand : candidates) {
        const QString remotePath = joinRemotePath(remoteDir, cand.fileName);
        auto it = effectiveEntries.constFind(remotePath);
        const bool hasConflict = (it != effectiveEntries.constEnd() && it->exists);

        if(!hasConflict) {
            SftpPlannedUpload task;
            task.localPath = cand.localPath;
            task.remotePath = remotePath;
            task.isDir = cand.isDir;
            task.isAppend = false;
            task.allowOverwrite = false;
            result.tasks.append(task);

            SftpRemoteEntry projected;
            projected.exists = true;
            projected.isDir = cand.isDir;
            projected.isLink = false;
            projected.size = cand.size;
            projected.modified = cand.modified;
            effectiveEntries.insert(remotePath, projected);
            continue;
        }

        const SftpRemoteEntry &remote = it.value();
        const bool typeMismatch = (cand.isDir != remote.isDir);
        SftpConflictAction decision = SftpConflictAction::Cancel;

        if(hasApplyAll && !(typeMismatch && applyAllAction == SftpConflictAction::Overwrite)) {
            decision = applyAllAction;
        }else{
            SftpConflictChoice choice = promptFn
                ? promptFn(cand, remote, remainingConflicts)
                : SftpConflictChoice{SftpConflictAction::Cancel, false};
            decision = choice.action;
            if(typeMismatch && decision == SftpConflictAction::Overwrite) {
                decision = SftpConflictAction::Skip;
            }
            if(choice.applyToAll && decision != SftpConflictAction::Cancel) {
                hasApplyAll = true;
                applyAllAction = decision;
            }
        }
        remainingConflicts--;

        if(decision == SftpConflictAction::Cancel) {
            result.cancelled = true;
            result.tasks.clear();
            result.skippedCount = 0;
            result.overwrittenCount = 0;
            return result;
        }
        if(decision == SftpConflictAction::Skip) {
            result.skippedCount++;
            continue;
        }

        if(!cand.isDir) {
            // For files targeting the same remotePath in one batch, keep only the final winning file.
            for(int i = result.tasks.size() - 1; i >= 0; --i) {
                if(result.tasks.at(i).remotePath == remotePath) {
                    result.tasks.removeAt(i);
                }
            }
        }else{
            // For directories targeting the same remotePath in one batch, merge both directories
            // so files from both A/foo and B/foo are uploaded into /dst/foo.
            for(int i = 0; i < result.tasks.size(); ++i) {
                if(result.tasks.at(i).remotePath == remotePath && result.tasks.at(i).isDir) {
                    result.tasks[i].allowOverwrite = true;
                }
            }
        }

        SftpPlannedUpload task;
        task.localPath = cand.localPath;
        task.remotePath = remotePath;
        task.isDir = cand.isDir;
        task.isAppend = false;
        task.allowOverwrite = cand.isDir ? true : originallyOnServer.contains(remotePath);
        result.tasks.append(task);
        result.overwrittenCount++;

        SftpRemoteEntry projected;
        projected.exists = true;
        projected.isDir = cand.isDir;
        projected.isLink = false;
        projected.size = cand.size;
        projected.modified = cand.modified;
        effectiveEntries.insert(remotePath, projected);
    }

    return result;
}

} // namespace SftpUploadPolicy
