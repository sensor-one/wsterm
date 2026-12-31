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
#include <QPoint>
#include <QRect>
#include <QSet>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QUuid>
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

inline SftpUploadPlanResult resolveTransferBatch(
    const QString &remoteDir,
    const QList<SftpUploadCandidate> &candidates,
    const QHash<QString, SftpRemoteEntry> &destinationEntries,
    const std::function<SftpConflictChoice(const SftpUploadCandidate &, const SftpRemoteEntry &, int remainingConflicts)> &promptFn)
{
    SftpUploadPlanResult result;
    if(remoteDir.isEmpty() || candidates.isEmpty()) {
        return result;
    }

    QHash<QString, SftpRemoteEntry> effectiveEntries;
    QSet<QString> originalConflicts;
    for(auto it = destinationEntries.constBegin(); it != destinationEntries.constEnd(); ++it) {
        if(it.value().exists) {
            const QString rp = joinRemotePath(remoteDir, it.key());
            effectiveEntries.insert(rp, it.value());
            originalConflicts.insert(rp);
        }
    }

    int remainingConflicts = 0;
    {
        QSet<QString> projectedPaths = originalConflicts;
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

        const SftpRemoteEntry &existing = it.value();
        const bool typeMismatch = (cand.isDir != existing.isDir);
        SftpConflictAction decision = SftpConflictAction::Cancel;

        if(hasApplyAll && !(typeMismatch && applyAllAction == SftpConflictAction::Overwrite)) {
            decision = applyAllAction;
        }else{
            SftpConflictChoice choice = promptFn
                ? promptFn(cand, existing, remainingConflicts)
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
        task.allowOverwrite = cand.isDir || originalConflicts.contains(remotePath);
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

inline SftpUploadPlanResult resolveUploadBatch(
    const QString &remoteDir,
    const QList<SftpUploadCandidate> &candidates,
    const QHash<QString, SftpRemoteEntry> &remoteEntries,
    const std::function<SftpConflictChoice(const SftpUploadCandidate &, const SftpRemoteEntry &, int)> &promptFn)
{
    return resolveTransferBatch(remoteDir, candidates, remoteEntries, promptFn);
}

inline bool isSafeSinglePathSegment(const QString &name)
{
    if(name.isEmpty() || name == QLatin1String(".") || name == QLatin1String("..")) {
        return false;
    }
    for(int i = 0; i < name.size(); ++i) {
        const QChar ch = name.at(i);
        if(ch == QLatin1Char('/') || ch == QLatin1Char('\\') || ch == QLatin1Char('\0') || ch == QLatin1Char(':')) {
            return false;
        }
    }
    return true;
}

inline bool resolvePathWithinDir(const QString &baseDir, const QString &relativePath, QString *resolvedOut)
{
    if(baseDir.isEmpty() || relativePath.isEmpty()) {
        return false;
    }
    if(relativePath.contains(QLatin1Char('\\')) || relativePath.contains(QLatin1Char('\0'))) {
        return false;
    }
    if(relativePath.startsWith(QLatin1Char('/'))) {
        return false;
    }
    const QStringList parts = relativePath.split(QLatin1Char('/'), QString::SkipEmptyParts);
    bool hasRealSegment = false;
    for(int i = 0; i < parts.size(); ++i) {
        const QString &seg = parts.at(i);
        if(seg == QLatin1String(".")) {
            continue;
        }
        if(seg == QLatin1String("..") || seg.contains(QLatin1Char(':'))) {
            return false;
        }
        hasRealSegment = true;
    }
    if(!hasRealSegment) {
        return false;
    }
    const QString baseClean = QDir::cleanPath(baseDir);
    const QString targetClean = QDir::cleanPath(baseClean + QLatin1Char('/') + relativePath);
    const QString basePrefix = baseClean.endsWith(QLatin1Char('/')) ? baseClean : (baseClean + QLatin1Char('/'));
#ifdef Q_OS_WIN
    const Qt::CaseSensitivity cs = Qt::CaseInsensitive;
#else
    const Qt::CaseSensitivity cs = Qt::CaseSensitive;
#endif
    if(!targetClean.startsWith(basePrefix, cs) || targetClean.size() <= basePrefix.size()) {
        return false;
    }
    if(resolvedOut != nullptr) {
        *resolvedOut = targetClean;
    }
    return true;
}

inline SftpUploadPlanResult resolveDownloadBatch(
    const QString &remoteDir,
    const QString &localDir,
    QList<SftpUploadCandidate> candidates,
    const std::function<SftpConflictChoice(const SftpUploadCandidate &, const SftpRemoteEntry &, int)> &promptFn)
{
    // Both directions pair local and remote paths by name. For downloads the
    // source metadata comes from the listing and the conflict snapshot is local.
    QList<SftpUploadCandidate> safeCandidates;
    QHash<QString, SftpRemoteEntry> localEntries;
    for(int i = 0; i < candidates.size(); ++i) {
        SftpUploadCandidate source = candidates.at(i);
        QString resolvedLocal;
        if(!isSafeSinglePathSegment(source.fileName)
           || !resolvePathWithinDir(localDir, source.fileName, &resolvedLocal)) {
            continue;
        }
        source.localPath = resolvedLocal;
        safeCandidates.append(source);
        const QFileInfo info(source.localPath);
        if(!info.exists()) {
            continue;
        }
        SftpRemoteEntry entry;
        entry.exists = true;
        entry.isDir = info.isDir();
        entry.isLink = info.isSymLink();
        entry.size = entry.isDir ? 0 : info.size();
        entry.modified = info.lastModified();
        localEntries.insert(source.fileName, entry);
    }
    candidates = safeCandidates;
    return resolveTransferBatch(remoteDir, candidates, localEntries, promptFn);
}

enum class SftpStatState
{
    NotFound = 0,
    Exists = 1,
    ExistsDirectory = 2,
    Error = 3
};

enum class SftpOpenIntent
{
    CreateTruncateStaging = 0, // Used strictly for temporary .part staging files, never the final remote target.
    AppendExisting = 1,
    CreateOrAppend = 2
};

enum class SftpUploadOpenMode
{
    StagedOverwrite = 0,
    StagedCreateExclusive = 1,
    DirectAppend = 2
};

struct SftpUploadOpenResult
{
    void *handle = nullptr;
    QByteArray tempPath;
    bool invalidPath = false;
    bool stagingCreateFailed = false;
};

enum class SftpStageFinalizeStatus
{
    Ok = 0,
    AlreadyExists = 1,
    StatFailed = 2,
    RenameFailedOriginalPreserved = 3,
    RollbackFailed = 4,
    TargetIsDirectory = 5,
    Aborted = 6
};

struct SftpStageFinalizeResult
{
    SftpStageFinalizeStatus status = SftpStageFinalizeStatus::Ok;
    int code = 0; // 0 ok, -1 already exists / target is dir, -3 rename/stat/rollback error, -999 aborted
    QByteArray backupPath;
};

struct SftpStageOps
{
    std::function<SftpStatState(const QByteArray &path)> statState;
    std::function<bool(const QByteArray &from, const QByteArray &to)> renameFile;
    std::function<bool(const QByteArray &path)> unlinkFile;
    std::function<bool()> isAborted;
};

inline QByteArray sanitizeUploadToken(const QByteArray &token)
{
    QByteArray out;
    out.reserve(token.size());
    for(char c : token) {
        if((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')
           || (c >= '0' && c <= '9') || c == '-' || c == '_') {
            out.append(c);
        }
    }
    return out;
}

inline QByteArray buildStagingTempPath(const QByteArray &remotePath,
                                       const QByteArray &token = QByteArray())
{
    const int slash = remotePath.lastIndexOf('/');
    QByteArray dir;
    QByteArray base;
    if(slash < 0) {
        // Relative path without directory component: stage in current working directory, NEVER in "/".
        base = remotePath;
    }else if(slash == 0) {
        dir = QByteArray("/");
        base = remotePath.mid(1);
    }else{
        dir = remotePath.left(slash);
        base = remotePath.mid(slash + 1);
    }
    if(base.isEmpty() || base == "." || base == "..") {
        return QByteArray();
    }
    QByteArray safeToken = sanitizeUploadToken(token);
    if(safeToken.isEmpty()) {
        safeToken = QUuid::createUuid().toString(QUuid::WithoutBraces).remove('-').left(12).toLatin1();
    }
    const QByteArray tempName = "." + base + ".fosterm-" + safeToken + ".part";
    if(dir.isEmpty()) {
        return tempName;
    }
    return (dir == "/" ? QByteArray("/") : (dir + "/")) + tempName;
}

inline SftpUploadOpenResult openUploadTarget(
    const QByteArray &remotePath,
    SftpUploadOpenMode mode,
    bool remoteExists,
    const QByteArray &uploadToken,
    const std::function<void *(const QByteArray &path, SftpOpenIntent intent)> &openFn)
{
    SftpUploadOpenResult res;
    if(!openFn || remotePath.isEmpty()) {
        res.invalidPath = true;
        return res;
    }

    if(mode == SftpUploadOpenMode::DirectAppend) {
        const SftpOpenIntent intent = remoteExists
            ? SftpOpenIntent::AppendExisting
            : SftpOpenIntent::CreateOrAppend;
        res.handle = openFn(remotePath, intent);
        return res;
    }

    // Both StagedOverwrite and StagedCreateExclusive MUST upload into a temporary staging file
    // and NEVER fall back to opening/truncating remotePath directly.
    const QByteArray tempPath = buildStagingTempPath(remotePath, uploadToken);
    if(tempPath.isEmpty()) {
        res.invalidPath = true;
        return res;
    }
    res.handle = openFn(tempPath, SftpOpenIntent::CreateTruncateStaging);
    if(res.handle == nullptr) {
        res.stagingCreateFailed = true;
        return res;
    }
    res.tempPath = tempPath;
    return res;
}

inline SftpStageFinalizeResult finalizeStagedUpload(const QByteArray &tempPath,
                                                    const QByteArray &finalPath,
                                                    bool createExclusive,
                                                    const SftpStageOps &ops)
{
    SftpStageFinalizeResult res;
    if(tempPath.isEmpty() || finalPath.isEmpty()) {
        return res;
    }

    auto checkAborted = [&]() -> bool {
        return ops.isAborted && ops.isAborted();
    };
    auto abortBeforeMove = [&]() -> SftpStageFinalizeResult {
        if(ops.unlinkFile) ops.unlinkFile(tempPath);
        SftpStageFinalizeResult r;
        r.status = SftpStageFinalizeStatus::Aborted;
        r.code = -999;
        return r;
    };

    if(checkAborted()) {
        return abortBeforeMove();
    }

    // ALWAYS verify target state & type right before final rename/backup swap in BOTH modes so:
    //  - a target that became a directory mid-upload is NEVER renamed to .bak or replaced by a file;
    //  - a stat error never proceeds blindly into overwriting an unknown remote entry.
    const SftpStatState st = ops.statState ? ops.statState(finalPath) : SftpStatState::Error;
    if(checkAborted()) {
        return abortBeforeMove();
    }
    if(st == SftpStatState::ExistsDirectory) {
        if(ops.unlinkFile) ops.unlinkFile(tempPath);
        res.status = SftpStageFinalizeStatus::TargetIsDirectory;
        res.code = -1;
        return res;
    }
    if(st == SftpStatState::Error) {
        if(ops.unlinkFile) ops.unlinkFile(tempPath);
        res.status = SftpStageFinalizeStatus::StatFailed;
        res.code = -3;
        return res;
    }

    if(createExclusive) {
        if(st == SftpStatState::Exists) {
            if(ops.unlinkFile) ops.unlinkFile(tempPath);
            res.status = SftpStageFinalizeStatus::AlreadyExists;
            res.code = -1;
            return res;
        }
        if(checkAborted()) {
            return abortBeforeMove();
        }
        if(!ops.renameFile || !ops.renameFile(tempPath, finalPath)) {
            if(ops.unlinkFile) ops.unlinkFile(tempPath);
            res.status = SftpStageFinalizeStatus::RenameFailedOriginalPreserved;
            res.code = -3;
            return res;
        }
        return res;
    }

    // Confirmed overwrite:
    // 1. Try direct rename first (works when target does not exist or server supports POSIX rename).
    if(checkAborted()) {
        return abortBeforeMove();
    }
    if(ops.renameFile && ops.renameFile(tempPath, finalPath)) {
        return res;
    }

    if(checkAborted()) {
        return abortBeforeMove();
    }
    if(st == SftpStatState::NotFound) {
        // Target did not exist before rename, so backup swap is not applicable.
        if(ops.unlinkFile) ops.unlinkFile(tempPath);
        res.status = SftpStageFinalizeStatus::RenameFailedOriginalPreserved;
        res.code = -3;
        return res;
    }

    // 2. Re-verify target type after first rename failure (another process may have replaced it with a directory).
    const SftpStatState st2 = ops.statState ? ops.statState(finalPath) : SftpStatState::Error;
    if(checkAborted()) {
        return abortBeforeMove();
    }
    if(st2 == SftpStatState::ExistsDirectory) {
        if(ops.unlinkFile) ops.unlinkFile(tempPath);
        res.status = SftpStageFinalizeStatus::TargetIsDirectory;
        res.code = -1;
        return res;
    }
    if(st2 == SftpStatState::Error) {
        if(ops.unlinkFile) ops.unlinkFile(tempPath);
        res.status = SftpStageFinalizeStatus::StatFailed;
        res.code = -3;
        return res;
    }
    if(st2 == SftpStatState::NotFound) {
        if(ops.renameFile && ops.renameFile(tempPath, finalPath)) {
            return res;
        }
        if(ops.unlinkFile) ops.unlinkFile(tempPath);
        res.status = SftpStageFinalizeStatus::RenameFailedOriginalPreserved;
        res.code = -3;
        return res;
    }

    // 3. Standard SFTP v3 rejects rename when destination file exists: swap via temporary backup for rollback safety.
    const QByteArray backupPath = tempPath + ".bak";
    if(ops.renameFile && ops.renameFile(finalPath, backupPath)) {
        auto rollbackAndReturn = [&](SftpStageFinalizeStatus okStatus, int okCode) -> SftpStageFinalizeResult {
            SftpStageFinalizeResult r;
            if(ops.renameFile(backupPath, finalPath)) {
                if(ops.unlinkFile) ops.unlinkFile(tempPath);
                r.status = okStatus;
                r.code = okCode;
                return r;
            }
            // Rollback also failed: NEVER delete backupPath! Report its exact path so the user can recover.
            if(ops.unlinkFile) ops.unlinkFile(tempPath);
            r.status = SftpStageFinalizeStatus::RollbackFailed;
            r.code = -3;
            r.backupPath = backupPath;
            return r;
        };

        // Verify the moved backup entry is NOT a directory (closes race between st2 and backup rename).
        const SftpStatState bakSt = ops.statState ? ops.statState(backupPath) : SftpStatState::Error;
        if(bakSt == SftpStatState::ExistsDirectory) {
            return rollbackAndReturn(SftpStageFinalizeStatus::TargetIsDirectory, -1);
        }
        if(bakSt == SftpStatState::Error) {
            return rollbackAndReturn(SftpStageFinalizeStatus::StatFailed, -3);
        }
        // If user cancelled after original was moved to backupPath, prioritize rollback to preserve original file.
        if(checkAborted()) {
            return rollbackAndReturn(SftpStageFinalizeStatus::Aborted, -999);
        }

        if(ops.renameFile(tempPath, finalPath)) {
            if(ops.unlinkFile) ops.unlinkFile(backupPath);
            return res;
        }
        // Final rename failed: roll back original file from backupPath and verify rollback result.
        return rollbackAndReturn(SftpStageFinalizeStatus::RenameFailedOriginalPreserved, -3);
    }

    // 4. Server refused backup rename (e.g., rename is disallowed):
    //    NEVER unlink finalPath! Preserve the original remote file untouched and remove only our temp file.
    if(ops.unlinkFile) ops.unlinkFile(tempPath);
    res.status = SftpStageFinalizeStatus::RenameFailedOriginalPreserved;
    res.code = -3;
    return res;
}

// A negative advertised size means the server omitted SSH_FILEXFER_ATTR_SIZE.
// Reserve 100% for a successful EOF, flush and close.
inline int downloadProgress(qint64 received, qint64 expected)
{
    return expected > 0 ? int(qBound(0.0, 100.0 * received / expected, 99.0)) : 0;
}

inline bool downloadSizeMatches(qint64 received, qint64 expected)
{
    return received >= 0 && (expected < 0 || received == expected);
}

inline QString formatTransferSpeed(double bytesPerSec)
{
    if(bytesPerSec < 0.0) {
        return QString();
    }
    if(bytesPerSec >= 1024.0 * 1024.0) {
        return QString::number(bytesPerSec / (1024.0 * 1024.0), 'f', 1) + QStringLiteral(" MB/s");
    }
    if(bytesPerSec >= 1024.0) {
        return QString::number(bytesPerSec / 1024.0, 'f', 1) + QStringLiteral(" KB/s");
    }
    return QString::number(bytesPerSec, 'f', 0) + QStringLiteral(" B/s");
}

inline double updateSmoothedSpeed(double prevEmaBytesPerSec, double sampleBytesPerSec)
{
    if(sampleBytesPerSec < 0.0) {
        return prevEmaBytesPerSec;
    }
    if(prevEmaBytesPerSec <= 0.0) {
        return sampleBytesPerSec;
    }
    const double alpha = 0.25;
    return alpha * sampleBytesPerSec + (1.0 - alpha) * prevEmaBytesPerSec;
}

inline QString formatTransferEta(qint64 remainingBytes, double speedBytesPerSec)
{
    if(remainingBytes <= 0 || speedBytesPerSec <= 1.0) {
        return QString();
    }
    const double rawSecs = double(remainingBytes) / speedBytesPerSec;
    if(rawSecs >= 100.0 * 3600.0) {
        return QStringLiteral(">99h");
    }
    const qint64 secs = qMax<qint64>(1, qRound64(rawSecs));
    if(secs < 60) {
        return QString::number(secs) + QStringLiteral("s");
    }
    if(secs < 3600) {
        const qint64 mins = secs / 60;
        const qint64 remSecs = secs % 60;
        return QStringLiteral("%1m %2s").arg(mins).arg(remSecs, 2, 10, QLatin1Char('0'));
    }
    const qint64 hours = secs / 3600;
    const qint64 remMins = (secs % 3600) / 60;
    return QStringLiteral("%1h %2m").arg(hours).arg(remMins, 2, 10, QLatin1Char('0'));
}

inline QString formatTransferProgressText(int percent,
                                          qint64 transferred,
                                          qint64 total,
                                          double speedBytesPerSec,
                                          bool compact = false,
                                          double etaSpeedBytesPerSec = -1.0)
{
    const QString speedText = formatTransferSpeed(speedBytesPerSec);
    QStringList parts;
    int clamped = 0;
    if(total >= 0) {
        clamped = qBound(0, percent, 100);
        parts.append(QString::number(clamped) + QStringLiteral("%"));
        if(!compact && transferred >= 0 && total > 0) {
            parts.append(formatByteSize(transferred) + QStringLiteral(" / ") + formatByteSize(total));
        }
    }else if(transferred >= 0) {
        parts.append(formatByteSize(transferred));
    }
    if(!speedText.isEmpty()) {
        parts.append(speedText);
    }
    if(total > 0 && transferred >= 0 && transferred < total && clamped < 100) {
        const double etaSpeed = (etaSpeedBytesPerSec >= 0.0) ? etaSpeedBytesPerSec : speedBytesPerSec;
        const QString etaText = formatTransferEta(total - transferred, etaSpeed);
        if(!etaText.isEmpty()) {
            parts.append(QStringLiteral("ETA ") + etaText);
        }
    }
    return parts.join(QStringLiteral("  "));
}

// Position a dialog centered inside anchorGlobalRect (the SFTP widget bounds).
// When the dialog fits within the anchor on an axis, keep it inside the anchor;
// always clamp within screenAvailRect so the dialog never extends off-screen.
inline QPoint computeCenteredDialogPos(const QRect &anchorGlobalRect,
                                       const QSize &dialogSize,
                                       const QRect &screenAvailRect)
{
    const QSize safeSize(qMax(1, dialogSize.width()), qMax(1, dialogSize.height()));
    QRect dlgRect(QPoint(0, 0), safeSize);

    if(anchorGlobalRect.isValid() && !anchorGlobalRect.isEmpty()) {
        dlgRect.moveCenter(anchorGlobalRect.center());
        if(safeSize.width() <= anchorGlobalRect.width()) {
            if(dlgRect.left() < anchorGlobalRect.left()) {
                dlgRect.moveLeft(anchorGlobalRect.left());
            }else if(dlgRect.right() > anchorGlobalRect.right()) {
                dlgRect.moveRight(anchorGlobalRect.right());
            }
        }
        if(safeSize.height() <= anchorGlobalRect.height()) {
            if(dlgRect.top() < anchorGlobalRect.top()) {
                dlgRect.moveTop(anchorGlobalRect.top());
            }else if(dlgRect.bottom() > anchorGlobalRect.bottom()) {
                dlgRect.moveBottom(anchorGlobalRect.bottom());
            }
        }
    }else if(screenAvailRect.isValid() && !screenAvailRect.isEmpty()) {
        dlgRect.moveCenter(screenAvailRect.center());
    }

    if(screenAvailRect.isValid() && !screenAvailRect.isEmpty()) {
        if(dlgRect.right() > screenAvailRect.right()) {
            dlgRect.moveRight(screenAvailRect.right());
        }
        if(dlgRect.left() < screenAvailRect.left()) {
            dlgRect.moveLeft(screenAvailRect.left());
        }
        if(dlgRect.bottom() > screenAvailRect.bottom()) {
            dlgRect.moveBottom(screenAvailRect.bottom());
        }
        if(dlgRect.top() < screenAvailRect.top()) {
            dlgRect.moveTop(screenAvailRect.top());
        }
    }
    return dlgRect.topLeft();
}

// Filter out stale keepalive global-request denials (e.g., "Global request keepalive@openssh.com failed")
// that libssh can leave in session->error after an idle keepalive round-trip, so SFTP operations never
// surface a misleading keepalive message as a transfer error.
inline QString sanitizeSshFallbackError(const QString &sshErr)
{
    const QString trimmed = sshErr.trimmed();
    if(trimmed.isEmpty()) {
        return QString();
    }
    if(trimmed.contains(QStringLiteral("keepalive@openssh.com"), Qt::CaseInsensitive)) {
        return QString();
    }
    return trimmed;
}

} // namespace SftpUploadPolicy
