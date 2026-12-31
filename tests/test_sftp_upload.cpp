#include <QCoreApplication>
#include <QTemporaryDir>
#include <QFile>
#include <QDir>
#include <QDebug>
#include <cstdio>

#include "qwosftpuploadpolicy.h"
#include "qwosftptransferpolicy.h"

static int g_pass = 0;
static int g_fail = 0;

static void check(bool cond, const char *desc)
{
    if(cond) {
        g_pass++;
    }else{
        g_fail++;
        std::fprintf(stderr, "FAIL: %s\n", desc);
    }
}

static SftpUploadCandidate makeCandidate(const QString &name, bool isDir = false, qint64 size = 100)
{
    SftpUploadCandidate c;
    c.localPath = QStringLiteral("C:/local/") + name;
    c.fileName = name;
    c.isDir = isDir;
    c.size = size;
    c.modified = QDateTime::fromSecsSinceEpoch(1700000100);
    return c;
}

static SftpRemoteEntry makeRemote(bool isDir = false, qint64 size = 50)
{
    SftpRemoteEntry r;
    r.exists = true;
    r.isDir = isDir;
    r.size = size;
    r.modified = QDateTime::fromSecsSinceEpoch(1700000000);
    return r;
}

static void testDownloadConflicts()
{
    using namespace SftpTransferPolicy;
    QTemporaryDir dir;
    check(dir.isValid(), "Temporary download directory is available");
    if(!dir.isValid()) {
        return;
    }
    QFile original(dir.filePath("existing"));
    check(original.open(QFile::WriteOnly) && original.write("old") == 3, "Create conflicting file");
    original.close();
    check(QDir(dir.path()).mkdir("folder"), "Create conflicting directory");
    const QList<SftpUploadCandidate> sources = {
        makeCandidate("new"), makeCandidate("existing"), makeCandidate("folder")
    };
    int prompts = 0;
    auto plan = SftpUploadPolicy::resolveDownloadBatch("/src", dir.path(), sources,
        [&](const SftpUploadCandidate &, const SftpRemoteEntry &, int remaining) {
            ++prompts;
            check(remaining == 3 - prompts, "Download conflict count includes mismatches");
            return prompts == 1 ? SftpConflictChoice{SftpConflictAction::Overwrite, true}
                                : SftpConflictChoice{SftpConflictAction::Cancel, false};
        });
    check(prompts == 2 && plan.cancelled && plan.tasks.isEmpty(),
          "Overwrite All asks again for mismatches and late Cancel discards every download");
    prompts = 0;
    plan = SftpUploadPolicy::resolveDownloadBatch("/src", dir.path(), sources,
        [&](const SftpUploadCandidate &, const SftpRemoteEntry &, int) {
            ++prompts;
            return SftpConflictChoice{SftpConflictAction::Skip, true};
        });
    check(prompts == 1 && plan.skippedCount == 2 && plan.tasks.size() == 1,
          "Download Skip All covers a subsequent type mismatch without prompting again");
    if(plan.tasks.size() != 1) {
        return;
    }
    const auto fresh = plan.tasks.first();
    const auto initial = filePolicy(fresh.isAppend, fresh.allowOverwrite);
    check(fresh.localPath == dir.filePath("new") && fresh.remotePath == "/src/new"
              && initial == QWoSshFtp::TP_CreateExclusive,
          "Absent local file is queued for exclusive creation with the correct paths");
    QFile late(fresh.localPath);
    check(late.open(QFile::WriteOnly) && late.write("other") == 5, "Create file after planning");
    late.close();
    check(!openDownloadTarget(late, initial), "Queued download refuses a newly created destination");
    QVariantMap task{{"command", "download"}, {"taskId", 7}, {"local", fresh.localPath},
                     {"remote", fresh.remotePath}, {"append", false}, {"allowOverwrite", false}};
    auto retryPolicy = [&]() {
        return filePolicy(task.value("append").toBool(), task.value("allowOverwrite").toBool());
    };
    recordDownloadOpen(task, task);
    check(retryPolicy() == QWoSshFtp::TP_CreateExclusive && !openDownloadTarget(late, retryPolicy()),
          "Pre-open progress and failed exclusive creation never authorize append on retry");
    check(late.open(QFile::ReadOnly) && late.readAll() == "other", "Unconfirmed file remains intact");
    late.close();

    plan = SftpUploadPolicy::resolveDownloadBatch("/src", dir.path(),
        {makeCandidate("missing-folder", true), makeCandidate("folder", true)},
        [](const SftpUploadCandidate &, const SftpRemoteEntry &, int) {
            return SftpConflictChoice{SftpConflictAction::Overwrite, false};
        });
    check(plan.tasks.size() == 2 && !plan.tasks.first().allowOverwrite && plan.tasks.last().allowOverwrite,
          "Only a confirmed directory merge permits overwriting child files");

    plan = SftpUploadPolicy::resolveDownloadBatch("/src", dir.path(),
        {makeCandidate("partial"), makeCandidate("existing")},
        [](const SftpUploadCandidate &, const SftpRemoteEntry &, int) {
            return SftpConflictChoice{SftpConflictAction::Overwrite, false};
        });
    check(plan.tasks.size() == 2 && plan.overwrittenCount == 1, "Only one overwrite is approved");
    for(const auto &entry : plan.tasks) {
        task["local"] = entry.localPath;
        task["remote"] = entry.remotePath;
        task["append"] = entry.isAppend;
        task["allowOverwrite"] = entry.allowOverwrite;
        const auto policy = retryPolicy();
        check(policy == (entry.localPath == original.fileName() ? QWoSshFtp::TP_Override
                                                               : QWoSshFtp::TP_CreateExclusive),
              "Only the confirmed conflict starts in overwrite mode");
        QFile file(entry.localPath);
        check(openDownloadTarget(file, policy) && file.size() == 0 && file.write("abc") == 3,
              "First attempt starts with an empty destination");
        file.close();
        QVariantMap opened = task;
        opened["downloadOpened"] = true;
        opened["local"] = dir.filePath("different-child");
        recordDownloadOpen(task, opened);
        check(retryPolicy() == policy, "Another child of the same directory cannot enable resume");
        opened["local"] = entry.localPath;
        recordDownloadOpen(task, opened);
        check(retryPolicy() == QWoSshFtp::TP_Append && !task.value("allowOverwrite").toBool(),
              "Successful open converts restart into resume and consumes overwrite permission");
        check(openDownloadTarget(file, retryPolicy()) && file.size() == 3 && file.write("def") == 3,
              "Resume uses the partial file offset");
        file.close();
        check(file.open(QFile::ReadOnly) && file.readAll() == "abcdef",
              "Restart preserves the original downloaded bytes");
    }
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    testDownloadConflicts();

    // 1. No conflicts -> zero prompts, all uploaded directly with isAppend=false (TP_Override)
    {
        QList<SftpUploadCandidate> cands = {
            makeCandidate("a.txt"),
            makeCandidate("b.bin"),
            makeCandidate("folder1", true, 0)
        };
        QHash<QString, SftpRemoteEntry> remote;
        int promptCount = 0;
        SftpUploadPlanResult res = SftpUploadPolicy::resolveUploadBatch(
            "/home/user", cands, remote,
            [&](const SftpUploadCandidate &, const SftpRemoteEntry &, int) {
                promptCount++;
                return SftpConflictChoice{SftpConflictAction::Cancel, false};
            });
        check(!res.cancelled, "no-conflict batch is not cancelled");
        check(promptCount == 0, "no-conflict batch invokes zero prompts");
        check(res.tasks.size() == 3, "no-conflict batch schedules all 3 tasks");
        check(res.tasks[0].remotePath == "/home/user/a.txt" && !res.tasks[0].isAppend, "first file remote path and override flag");
        check(res.tasks[2].isDir && res.tasks[2].remotePath == "/home/user/folder1", "folder scheduled properly");
    }

    // 2. Single file conflict -> Overwrite schedules TP_Override (isAppend=false)
    {
        QList<SftpUploadCandidate> cands = { makeCandidate("a.txt") };
        QHash<QString, SftpRemoteEntry> remote;
        remote.insert("a.txt", makeRemote());
        int seenRemaining = -1;
        SftpUploadPlanResult res = SftpUploadPolicy::resolveUploadBatch(
            "/", cands, remote,
            [&](const SftpUploadCandidate &c, const SftpRemoteEntry &, int rem) {
                seenRemaining = rem;
                check(c.fileName == "a.txt", "conflict prompt receives matching file");
                return SftpConflictChoice{SftpConflictAction::Overwrite, false};
            });
        check(!res.cancelled, "overwrite not cancelled");
        check(seenRemaining == 1, "single conflict reports remaining=1");
        check(res.tasks.size() == 1 && !res.tasks[0].isAppend, "overwrite schedules task with isAppend=false");
        check(res.tasks[0].remotePath == "/a.txt", "root directory path join avoids double slash");
        check(res.overwrittenCount == 1 && res.skippedCount == 0, "overwrite counts accurate");
    }

    // 3. Single file conflict -> Skip actually omits the file (does NOT upload or append!)
    {
        QList<SftpUploadCandidate> cands = { makeCandidate("a.txt") };
        QHash<QString, SftpRemoteEntry> remote;
        remote.insert("a.txt", makeRemote());
        SftpUploadPlanResult res = SftpUploadPolicy::resolveUploadBatch(
            "/tmp", cands, remote,
            [&](const SftpUploadCandidate &, const SftpRemoteEntry &, int) {
                return SftpConflictChoice{SftpConflictAction::Skip, false};
            });
        check(!res.cancelled, "skip is not cancel");
        check(res.tasks.isEmpty(), "skip produces zero upload tasks");
        check(res.skippedCount == 1 && res.overwrittenCount == 0, "skip counts accurate");
    }

    // 4. Mixed batch: new + conflict + new + conflict, Apply-to-all Skip -> uploads ONLY new files
    {
        QList<SftpUploadCandidate> cands = {
            makeCandidate("new1.txt"),
            makeCandidate("dup1.txt"),
            makeCandidate("new2.txt"),
            makeCandidate("dup2.txt")
        };
        QHash<QString, SftpRemoteEntry> remote;
        remote.insert("dup1.txt", makeRemote());
        remote.insert("dup2.txt", makeRemote());
        int promptCount = 0;
        int firstRemaining = -1;
        SftpUploadPlanResult res = SftpUploadPolicy::resolveUploadBatch(
            "/data", cands, remote,
            [&](const SftpUploadCandidate &c, const SftpRemoteEntry &, int rem) {
                promptCount++;
                firstRemaining = rem;
                check(c.fileName == "dup1.txt", "first conflict prompted is dup1.txt");
                return SftpConflictChoice{SftpConflictAction::Skip, true};
            });
        check(!res.cancelled, "apply-all skip not cancelled");
        check(promptCount == 1, "apply-all skip prompts only once");
        check(firstRemaining == 2, "remaining conflicts count starts at 2");
        check(res.tasks.size() == 2, "both non-conflicting files still scheduled");
        check(res.tasks[0].remotePath == "/data/new1.txt" && res.tasks[1].remotePath == "/data/new2.txt", "only non-conflicting files uploaded");
        check(res.skippedCount == 2 && res.overwrittenCount == 0, "both conflicts skipped");
    }

    // 5. Mixed batch: Apply-to-all Overwrite -> prompts once, overwrites all compatible conflicts + uploads new
    {
        QList<SftpUploadCandidate> cands = {
            makeCandidate("new1.txt"),
            makeCandidate("dup1.txt"),
            makeCandidate("dup2.txt"),
            makeCandidate("dir1", true, 0)
        };
        QHash<QString, SftpRemoteEntry> remote;
        remote.insert("dup1.txt", makeRemote(false));
        remote.insert("dup2.txt", makeRemote(false));
        remote.insert("dir1", makeRemote(true, 0));
        int promptCount = 0;
        SftpUploadPlanResult res = SftpUploadPolicy::resolveUploadBatch(
            "/srv", cands, remote,
            [&](const SftpUploadCandidate &, const SftpRemoteEntry &, int rem) {
                promptCount++;
                check(rem == 3, "three total conflicts counted");
                return SftpConflictChoice{SftpConflictAction::Overwrite, true};
            });
        check(!res.cancelled, "apply-all overwrite not cancelled");
        check(promptCount == 1, "apply-all overwrite prompts only once");
        check(res.tasks.size() == 4, "all 4 tasks scheduled");
        check(res.overwrittenCount == 3 && res.skippedCount == 0, "all 3 conflicts overwritten");
    }

    // 6. Cancel on second conflict aborts ENTIRE batch cleanly (zero tasks!)
    {
        QList<SftpUploadCandidate> cands = {
            makeCandidate("new1.txt"),
            makeCandidate("dup1.txt"),
            makeCandidate("dup2.txt")
        };
        QHash<QString, SftpRemoteEntry> remote;
        remote.insert("dup1.txt", makeRemote());
        remote.insert("dup2.txt", makeRemote());
        int call = 0;
        SftpUploadPlanResult res = SftpUploadPolicy::resolveUploadBatch(
            "/srv", cands, remote,
            [&](const SftpUploadCandidate &, const SftpRemoteEntry &, int) {
                call++;
                if(call == 1) {
                    return SftpConflictChoice{SftpConflictAction::Overwrite, false};
                }
                return SftpConflictChoice{SftpConflictAction::Cancel, false};
            });
        check(res.cancelled, "cancel sets cancelled=true");
        check(res.tasks.isEmpty(), "cancel clears all tasks so no partial upload happens");
    }

    // 7. Type mismatch guard: even after Apply-to-all Overwrite, file vs remote dir MUST re-prompt & cannot overwrite
    {
        QList<SftpUploadCandidate> cands = {
            makeCandidate("dup1.txt", false),
            makeCandidate("clash", false) // local file, remote dir!
        };
        QHash<QString, SftpRemoteEntry> remote;
        remote.insert("dup1.txt", makeRemote(false));
        remote.insert("clash", makeRemote(true, 0));
        int promptCount = 0;
        SftpUploadPlanResult res = SftpUploadPolicy::resolveUploadBatch(
            "/srv", cands, remote,
            [&](const SftpUploadCandidate &c, const SftpRemoteEntry &, int) {
                promptCount++;
                if(c.fileName == "dup1.txt") {
                    return SftpConflictChoice{SftpConflictAction::Overwrite, true};
                }
                // Even if caller somehow returned Overwrite on type mismatch, policy coerces to Skip
                return SftpConflictChoice{SftpConflictAction::Overwrite, false};
            });
        check(!res.cancelled, "type mismatch skipped without cancelling");
        check(promptCount == 2, "type mismatch re-prompts even under apply-to-all Overwrite");
        check(res.tasks.size() == 1 && res.tasks[0].remotePath == "/srv/dup1.txt", "type mismatch item is skipped, compatible item uploaded");
        check(res.skippedCount == 1 && res.overwrittenCount == 1, "mismatch counted as skipped");
    }

    // 8. Drop URL collection: filters non-local/non-existent and deduplicates
    {
        QTemporaryDir tmp;
        check(tmp.isValid(), "temp dir created");
        QString f1 = tmp.filePath("alpha.txt");
        {
            QFile f(f1);
            f.open(QIODevice::WriteOnly);
            f.write("hello");
        }
        QString sub = tmp.filePath("subdir");
        QDir().mkdir(sub);

        QList<QUrl> urls = {
            QUrl::fromLocalFile(f1),
            QUrl::fromLocalFile(f1), // duplicate
            QUrl::fromLocalFile(tmp.filePath("missing.txt")),
            QUrl("https://example.com/file.txt"),
            QUrl::fromLocalFile(sub)
        };
        QList<QFileInfo> infos = SftpUploadPolicy::collectDropFileInfos(urls);
        check(infos.size() == 2, "collectDropFileInfos keeps 2 unique existing local entries");
        check(infos[0].fileName() == "alpha.txt" && !infos[0].isDir(), "first drop entry is alpha.txt");
        check(infos[1].fileName() == "subdir" && infos[1].isDir(), "second drop entry is subdir");
    }

    // 9. Byte size formatting sanity
    {
        check(SftpUploadPolicy::formatByteSize(0) == "0 B", "format 0 B");
        check(SftpUploadPolicy::formatByteSize(512) == "512 B", "format 512 B");
        check(SftpUploadPolicy::formatByteSize(1536) == "1.50 KB", "format 1.50 KB");
        check(SftpUploadPolicy::formatByteSize(2 * 1024 * 1024) == "2.00 MB", "format 2.00 MB");
    }

    // 10. Regression P1-1: Same-batch duplicate target path (A/foo & B/foo -> /dst/foo)
    {
        SftpUploadCandidate cA;
        cA.localPath = "C:/A/foo";
        cA.fileName = "foo";
        cA.size = 100;
        SftpUploadCandidate cB;
        cB.localPath = "C:/B/foo";
        cB.fileName = "foo";
        cB.size = 200;

        QHash<QString, SftpRemoteEntry> emptyRemote;

        // 10a. User skips duplicate in batch -> only A/foo planned, allowOverwrite=false (uses O_EXCL)
        int promptsSkip = 0;
        SftpUploadPlanResult resSkip = SftpUploadPolicy::resolveUploadBatch(
            "/dst", {cA, cB}, emptyRemote,
            [&](const SftpUploadCandidate &cand, const SftpRemoteEntry &rem, int remCount) {
                promptsSkip++;
                check(cand.localPath == "C:/B/foo", "same-batch collision prompts on second candidate B/foo");
                check(rem.size == 100, "same-batch collision shows first candidate metadata");
                check(remCount == 1, "same-batch collision counted in remainingConflicts");
                return SftpConflictChoice{SftpConflictAction::Skip, false};
            });
        check(!resSkip.cancelled && promptsSkip == 1, "same-batch collision prompted once (Skip)");
        check(resSkip.tasks.size() == 1 && resSkip.tasks[0].localPath == "C:/A/foo", "Skip keeps first candidate A/foo");
        check(!resSkip.tasks[0].allowOverwrite, "brand-new file uses O_EXCL (allowOverwrite=false)");

        // 10b. User chooses Overwrite on B/foo -> replaces A/foo in plan (still 1 task, allowOverwrite=false since remote had no file)
        int promptsOver = 0;
        SftpUploadPlanResult resOver = SftpUploadPolicy::resolveUploadBatch(
            "/dst", {cA, cB}, emptyRemote,
            [&](const SftpUploadCandidate &, const SftpRemoteEntry &, int) {
                promptsOver++;
                return SftpConflictChoice{SftpConflictAction::Overwrite, false};
            });
        check(!resOver.cancelled && promptsOver == 1, "same-batch collision prompted once (Overwrite)");
        check(resOver.tasks.size() == 1 && resOver.tasks[0].localPath == "C:/B/foo", "Overwrite replaces earlier planned task so only B/foo uploads");
        check(!resOver.tasks[0].allowOverwrite, "replaced batch task for non-existent remote file still keeps allowOverwrite=false");

        // 10c. Existing remote file confirmed Overwrite -> allowOverwrite=true
        QHash<QString, SftpRemoteEntry> existingRemote;
        existingRemote.insert("foo", makeRemote(false, 50));
        SftpUploadPlanResult resExist = SftpUploadPolicy::resolveUploadBatch(
            "/dst", {cA}, existingRemote,
            [](const SftpUploadCandidate &, const SftpRemoteEntry &, int) {
                return SftpConflictChoice{SftpConflictAction::Overwrite, false};
            });
        check(resExist.tasks.size() == 1 && resExist.tasks[0].allowOverwrite, "confirmed overwrite on existing remote file sets allowOverwrite=true");
    }

    // 11. Regression P2-3: Same-name directories in one batch (A/foo/ + B/foo/ -> /dst/foo/) MUST merge both dirs
    {
        SftpUploadCandidate dA;
        dA.localPath = "C:/A/foo";
        dA.fileName = "foo";
        dA.isDir = true;
        SftpUploadCandidate dB;
        dB.localPath = "C:/B/foo";
        dB.fileName = "foo";
        dB.isDir = true;

        QHash<QString, SftpRemoteEntry> emptyRemote;
        int promptsDir = 0;
        SftpUploadPlanResult resDir = SftpUploadPolicy::resolveUploadBatch(
            "/dst", {dA, dB}, emptyRemote,
            [&](const SftpUploadCandidate &cand, const SftpRemoteEntry &rem, int) {
                promptsDir++;
                check(cand.localPath == "C:/B/foo" && cand.isDir && rem.isDir,
                      "same-batch directory collision prompts on second dir B/foo");
                return SftpConflictChoice{SftpConflictAction::Overwrite, false};
            });
        check(!resDir.cancelled && promptsDir == 1, "same-batch dir collision prompted once");
        check(resDir.tasks.size() == 2, "same-batch dir Overwrite keeps BOTH directories for merging");
        check(resDir.tasks[0].localPath == "C:/A/foo" && resDir.tasks[0].remotePath == "/dst/foo" && resDir.tasks[0].allowOverwrite,
              "first dir A/foo kept and marked allowOverwrite=true for merge");
        check(resDir.tasks[1].localPath == "C:/B/foo" && resDir.tasks[1].remotePath == "/dst/foo" && resDir.tasks[1].allowOverwrite,
              "second dir B/foo kept and marked allowOverwrite=true for merge");
    }

    // 12. Regression Round-4 #1: Server allows unlink but rejects rename -> MUST preserve original file!
    {
        QHash<QByteArray, QByteArray> fs;
        fs.insert("/dst/config.ini", "ORIGINAL_CONTENT");
        fs.insert("/dst/.config.ini.fosterm-tok1.part", "NEW_CONTENT");

        SftpUploadPolicy::SftpStageOps ops;
        ops.statState = [&](const QByteArray &p) {
            return fs.contains(p) ? SftpUploadPolicy::SftpStatState::Exists
                                  : SftpUploadPolicy::SftpStatState::NotFound;
        };
        ops.renameFile = [&](const QByteArray &, const QByteArray &) {
            return false; // Server disallows rename completely
        };
        ops.unlinkFile = [&](const QByteArray &p) {
            return fs.remove(p) > 0; // Server DOES allow unlink
        };

        const SftpUploadPolicy::SftpStageFinalizeResult fin = SftpUploadPolicy::finalizeStagedUpload(
            "/dst/.config.ini.fosterm-tok1.part", "/dst/config.ini", false, ops);
        check(fin.code == -3, "rename-disallowed finalize returns -3");
        check(fin.status == SftpUploadPolicy::SftpStageFinalizeStatus::RenameFailedOriginalPreserved,
              "rename-disallowed reports RenameFailedOriginalPreserved");
        check(fs.contains("/dst/config.ini") && fs.value("/dst/config.ini") == "ORIGINAL_CONTENT",
              "original target file is preserved intact when rename is rejected");
        check(!fs.contains("/dst/.config.ini.fosterm-tok1.part"),
              "staged temp file is cleaned up on rename rejection");
        check(fs.size() == 1, "exactly 1 file (original) remains on server");
    }

    // 13. Regression Round-4 #1b: SFTP v3 backup swap succeeds, rollback succeeds, and rollback failure preserves backupPath
    {
        // 13a. Standard SFTP v3: direct rename fails when destination exists, backup swap succeeds
        QHash<QByteArray, QByteArray> fs;
        fs.insert("/dst/app.bin", "OLD_BIN");
        fs.insert("/dst/.app.bin.fosterm-t2.part", "NEW_BIN");

        SftpUploadPolicy::SftpStageOps ops;
        ops.statState = [&](const QByteArray &p) {
            return fs.contains(p) ? SftpUploadPolicy::SftpStatState::Exists
                                  : SftpUploadPolicy::SftpStatState::NotFound;
        };
        ops.renameFile = [&](const QByteArray &from, const QByteArray &to) {
            if(!fs.contains(from) || fs.contains(to)) {
                return false; // Strict SFTP v3: refuses overwrite rename
            }
            fs.insert(to, fs.take(from));
            return true;
        };
        ops.unlinkFile = [&](const QByteArray &p) {
            return fs.remove(p) > 0;
        };

        const SftpUploadPolicy::SftpStageFinalizeResult finOk = SftpUploadPolicy::finalizeStagedUpload(
            "/dst/.app.bin.fosterm-t2.part", "/dst/app.bin", false, ops);
        check(finOk.code == 0 && finOk.status == SftpUploadPolicy::SftpStageFinalizeStatus::Ok,
              "SFTP v3 backup swap succeeds cleanly");
        check(fs.value("/dst/app.bin") == "NEW_BIN" && fs.size() == 1,
              "SFTP v3 backup swap replaces target and removes backup");

        // 13b. Backup rename succeeds, second rename fails, rollback succeeds -> original restored
        QHash<QByteArray, QByteArray> fsRbOk;
        fsRbOk.insert("/dst/app.bin", "OLD_BIN");
        fsRbOk.insert("/dst/.app.bin.fosterm-t3.part", "NEW_BIN");
        SftpUploadPolicy::SftpStageOps opsRbOk;
        opsRbOk.statState = [&](const QByteArray &p) {
            return fsRbOk.contains(p) ? SftpUploadPolicy::SftpStatState::Exists
                                      : SftpUploadPolicy::SftpStatState::NotFound;
        };
        opsRbOk.renameFile = [&](const QByteArray &from, const QByteArray &to) {
            if(from == "/dst/.app.bin.fosterm-t3.part" && to == "/dst/app.bin") {
                return false; // fail moving temp -> target
            }
            if(!fsRbOk.contains(from) || fsRbOk.contains(to)) {
                return false;
            }
            fsRbOk.insert(to, fsRbOk.take(from));
            return true;
        };
        opsRbOk.unlinkFile = [&](const QByteArray &p) { return fsRbOk.remove(p) > 0; };

        const SftpUploadPolicy::SftpStageFinalizeResult finRbOk = SftpUploadPolicy::finalizeStagedUpload(
            "/dst/.app.bin.fosterm-t3.part", "/dst/app.bin", false, opsRbOk);
        check(finRbOk.code == -3
              && finRbOk.status == SftpUploadPolicy::SftpStageFinalizeStatus::RenameFailedOriginalPreserved,
              "successful rollback reports RenameFailedOriginalPreserved");
        check(fsRbOk.value("/dst/app.bin") == "OLD_BIN" && fsRbOk.size() == 1,
              "successful rollback restores exact original file and removes temp");

        // 13c. Backup rename succeeds, second rename fails, AND rollback ALSO fails -> backupPath preserved and reported!
        QHash<QByteArray, QByteArray> fsRbFail;
        fsRbFail.insert("/dst/app.bin", "OLD_BIN");
        fsRbFail.insert("/dst/.app.bin.fosterm-t4.part", "NEW_BIN");
        int renameCalls = 0;
        SftpUploadPolicy::SftpStageOps opsRbFail;
        opsRbFail.statState = [&](const QByteArray &p) {
            return fsRbFail.contains(p) ? SftpUploadPolicy::SftpStatState::Exists
                                        : SftpUploadPolicy::SftpStatState::NotFound;
        };
        opsRbFail.renameFile = [&](const QByteArray &from, const QByteArray &to) {
            renameCalls++;
            if(renameCalls == 2 && from == "/dst/app.bin" && to == "/dst/.app.bin.fosterm-t4.part.bak") {
                fsRbFail.insert(to, fsRbFail.take(from));
                return true; // only backup rename succeeds
            }
            return false; // direct rename, commit rename, and rollback rename all fail
        };
        opsRbFail.unlinkFile = [&](const QByteArray &p) { return fsRbFail.remove(p) > 0; };

        const SftpUploadPolicy::SftpStageFinalizeResult finRbFail = SftpUploadPolicy::finalizeStagedUpload(
            "/dst/.app.bin.fosterm-t4.part", "/dst/app.bin", false, opsRbFail);
        check(finRbFail.code == -3
              && finRbFail.status == SftpUploadPolicy::SftpStageFinalizeStatus::RollbackFailed,
              "failed rollback reports RollbackFailed");
        check(finRbFail.backupPath == "/dst/.app.bin.fosterm-t4.part.bak",
              "failed rollback returns exact backupPath for user recovery");
        check(fsRbFail.value("/dst/.app.bin.fosterm-t4.part.bak") == "OLD_BIN",
              "failed rollback NEVER deletes backupPath and keeps original content intact");
    }

    // 14. Regression Round-4 #2: Staging temp creation failure MUST abort without touching/truncating target;
    //     empty uploadToken (e.g., remote edit sync) MUST auto-generate a staging token; TP_Append NEVER truncates.
    {
        QByteArray openedPath;
        int openCalls = 0;
        SftpUploadPolicy::SftpOpenIntent seenIntent = SftpUploadPolicy::SftpOpenIntent::AppendExisting;

        // 14a. Server forbids creating .part temp files -> MUST abort, NEVER open /dst/secret.conf
        const SftpUploadPolicy::SftpUploadOpenResult failRes = SftpUploadPolicy::openUploadTarget(
            "/dst/secret.conf",
            SftpUploadPolicy::SftpUploadOpenMode::StagedOverwrite,
            true,
            QByteArray(), // empty uploadToken, like remote file edit sync
            [&](const QByteArray &path, SftpUploadPolicy::SftpOpenIntent intent) -> void * {
                openCalls++;
                openedPath = path;
                seenIntent = intent;
                return nullptr; // server rejects creating staging temp file
            });
        check(failRes.handle == nullptr && failRes.stagingCreateFailed,
              "temp creation failure aborts upload and sets stagingCreateFailed");
        check(openCalls == 1, "openUploadTarget does NOT fall back to a second sftp_open on remote target");
        check(openedPath.startsWith("/dst/.secret.conf.fosterm-") && openedPath.endsWith(".part"),
              "empty uploadToken auto-generates per-upload .fosterm-<uuid>.part staging path");
        check(openedPath != "/dst/secret.conf", "original target file is never opened or truncated");
        check(seenIntent == SftpUploadPolicy::SftpOpenIntent::CreateTruncateStaging,
              "staging open uses CreateTruncateStaging only on temp path");

        // 14b. Same-token retry uses deterministic staging temp path
        int dummyHandle = 42;
        const SftpUploadPolicy::SftpUploadOpenResult okRes = SftpUploadPolicy::openUploadTarget(
            "/rootfile.txt",
            SftpUploadPolicy::SftpUploadOpenMode::StagedCreateExclusive,
            false,
            "task_01/../bad",
            [&](const QByteArray &path, SftpUploadPolicy::SftpOpenIntent) -> void * {
                openedPath = path;
                return &dummyHandle;
            });
        check(okRes.handle == &dummyHandle && okRes.tempPath == "/.rootfile.txt.fosterm-task_01bad.part",
              "uploadToken is sanitized and root staging path avoids double slash");

        // 14c. TP_Append opens target with AppendExisting / CreateOrAppend, never CreateTruncateStaging
        SftpUploadPolicy::SftpOpenIntent appendIntent1 = SftpUploadPolicy::SftpOpenIntent::CreateTruncateStaging;
        SftpUploadPolicy::openUploadTarget(
            "/dst/log.txt", SftpUploadPolicy::SftpUploadOpenMode::DirectAppend, true, QByteArray(),
            [&](const QByteArray &, SftpUploadPolicy::SftpOpenIntent intent) -> void * {
                appendIntent1 = intent;
                return &dummyHandle;
            });
        SftpUploadPolicy::SftpOpenIntent appendIntent2 = SftpUploadPolicy::SftpOpenIntent::CreateTruncateStaging;
        SftpUploadPolicy::openUploadTarget(
            "/dst/log.txt", SftpUploadPolicy::SftpUploadOpenMode::DirectAppend, false, QByteArray(),
            [&](const QByteArray &, SftpUploadPolicy::SftpOpenIntent intent) -> void * {
                appendIntent2 = intent;
                return &dummyHandle;
            });
        check(appendIntent1 == SftpUploadPolicy::SftpOpenIntent::AppendExisting,
              "DirectAppend on existing file uses AppendExisting (never O_TRUNC)");
        check(appendIntent2 == SftpUploadPolicy::SftpOpenIntent::CreateOrAppend,
              "DirectAppend on missing file uses CreateOrAppend (never O_TRUNC)");

        // 14d. TP_CreateExclusive finalize aborts safely when stat returns Error (e.g., permission denied)
        QHash<QByteArray, QByteArray> fsExcl;
        fsExcl.insert("/dst/.new.txt.fosterm-t5.part", "DATA");
        SftpUploadPolicy::SftpStageOps opsErr;
        opsErr.statState = [](const QByteArray &) { return SftpUploadPolicy::SftpStatState::Error; };
        opsErr.renameFile = [](const QByteArray &, const QByteArray &) { return true; };
        opsErr.unlinkFile = [&](const QByteArray &p) { return fsExcl.remove(p) > 0; };
        const SftpUploadPolicy::SftpStageFinalizeResult finStatErr = SftpUploadPolicy::finalizeStagedUpload(
            "/dst/.new.txt.fosterm-t5.part", "/dst/new.txt", true, opsErr);
        check(finStatErr.code == -3 && finStatErr.status == SftpUploadPolicy::SftpStageFinalizeStatus::StatFailed,
              "TP_CreateExclusive finalize aborts on stat error instead of risking overwrite");
        check(fsExcl.isEmpty(), "TP_CreateExclusive cleans up temp file on stat error");

        // 14e. Relative path staging MUST stay in relative directory, NEVER root "/"
        check(SftpUploadPolicy::buildStagingTempPath("foo.txt", "abc123") == ".foo.txt.fosterm-abc123.part",
              "relative filename stages in current dir, not root /");
        check(SftpUploadPolicy::buildStagingTempPath("sub/dir/foo.txt", "abc123") == "sub/dir/.foo.txt.fosterm-abc123.part",
              "relative nested path stages in same relative subdir");

        // 14f. Regression P1-2: Target becoming a directory mid-upload or stat error in TP_Override MUST NOT rename/replace!
        {
            int dirRenameCalls = 0;
            bool tempUnlinked = false;
            SftpUploadPolicy::SftpStageOps opsDir;
            opsDir.statState = [](const QByteArray &) { return SftpUploadPolicy::SftpStatState::ExistsDirectory; };
            opsDir.renameFile = [&](const QByteArray &, const QByteArray &) {
                dirRenameCalls++;
                return true;
            };
            opsDir.unlinkFile = [&](const QByteArray &p) {
                if(p == "/dst/.target.fosterm-t6.part") tempUnlinked = true;
                return true;
            };
            const SftpUploadPolicy::SftpStageFinalizeResult finDir = SftpUploadPolicy::finalizeStagedUpload(
                "/dst/.target.fosterm-t6.part", "/dst/target", false, opsDir);
            check(finDir.code == -1 && finDir.status == SftpUploadPolicy::SftpStageFinalizeStatus::TargetIsDirectory,
                  "P1-2: TP_Override finalize rejects target that became a directory");
            check(dirRenameCalls == 0, "P1-2: directory target is NEVER renamed to .bak or overwritten");
            check(tempUnlinked, "P1-2: temp file is cleaned up when target is a directory");
        }
        {
            int errRenameCalls = 0;
            bool tempUnlinked = false;
            SftpUploadPolicy::SftpStageOps opsErrOver;
            opsErrOver.statState = [](const QByteArray &) { return SftpUploadPolicy::SftpStatState::Error; };
            opsErrOver.renameFile = [&](const QByteArray &, const QByteArray &) {
                errRenameCalls++;
                return true;
            };
            opsErrOver.unlinkFile = [&](const QByteArray &p) {
                if(p == "/dst/.target.fosterm-t7.part") tempUnlinked = true;
                return true;
            };
            const SftpUploadPolicy::SftpStageFinalizeResult finErr = SftpUploadPolicy::finalizeStagedUpload(
                "/dst/.target.fosterm-t7.part", "/dst/target", false, opsErrOver);
            check(finErr.code == -3 && finErr.status == SftpUploadPolicy::SftpStageFinalizeStatus::StatFailed,
                  "P1-2: TP_Override finalize aborts on stat error instead of risking directory overwrite");
            check(errRenameCalls == 0 && tempUnlinked, "P1-2: no rename occurs on stat error and temp is cleaned up");
        }

        // 15. Regression Round-6 P1-1: Cancel during lstat, during first rename failure, and after backup move
        {
            // 15a. Cancel triggered during initial lstat -> MUST abort (-999) with 0 renames
            bool aborted = false;
            int renames = 0;
            bool unlinked = false;
            SftpUploadPolicy::SftpStageOps ops;
            ops.isAborted = [&]() { return aborted; };
            ops.statState = [&](const QByteArray &) {
                aborted = true; // user cancels while lstat is in flight
                return SftpUploadPolicy::SftpStatState::Exists;
            };
            ops.renameFile = [&](const QByteArray &, const QByteArray &) {
                renames++;
                return true;
            };
            ops.unlinkFile = [&](const QByteArray &p) {
                if(p == "/dst/.f.fosterm-c1.part") unlinked = true;
                return true;
            };
            const auto fin = SftpUploadPolicy::finalizeStagedUpload("/dst/.f.fosterm-c1.part", "/dst/f", false, ops);
            check(fin.code == -999 && fin.status == SftpUploadPolicy::SftpStageFinalizeStatus::Aborted,
                  "P1-1: cancel during lstat aborts with -999");
            check(renames == 0 && unlinked, "P1-1: cancel during lstat performs 0 renames and cleans temp");
        }
        {
            // 15b. Cancel triggered during first rename failure -> MUST abort (-999) without backup swap
            bool aborted = false;
            int renames = 0;
            bool unlinked = false;
            SftpUploadPolicy::SftpStageOps ops;
            ops.isAborted = [&]() { return aborted; };
            ops.statState = [&](const QByteArray &) { return SftpUploadPolicy::SftpStatState::Exists; };
            ops.renameFile = [&](const QByteArray &, const QByteArray &) {
                renames++;
                aborted = true; // user cancels while first rename fails
                return false;
            };
            ops.unlinkFile = [&](const QByteArray &p) {
                if(p == "/dst/.f.fosterm-c2.part") unlinked = true;
                return true;
            };
            const auto fin = SftpUploadPolicy::finalizeStagedUpload("/dst/.f.fosterm-c2.part", "/dst/f", false, ops);
            check(fin.code == -999 && fin.status == SftpUploadPolicy::SftpStageFinalizeStatus::Aborted,
                  "P1-1: cancel during first rename failure aborts with -999");
            check(renames == 1 && unlinked, "P1-1: cancel during first rename failure skips backup swap");
        }
        {
            // 15c. Cancel triggered AFTER original moved to backupPath -> MUST roll back original!
            QHash<QByteArray, QByteArray> fs;
            fs.insert("/dst/f", "ORIG");
            fs.insert("/dst/.f.fosterm-c3.part", "NEW");
            bool aborted = false;
            SftpUploadPolicy::SftpStageOps ops;
            ops.isAborted = [&]() { return aborted; };
            ops.statState = [&](const QByteArray &p) {
                if(p == "/dst/.f.fosterm-c3.part.bak") {
                    aborted = true; // cancel arrives right after original was moved to .bak
                }
                return fs.contains(p) ? SftpUploadPolicy::SftpStatState::Exists
                                      : SftpUploadPolicy::SftpStatState::NotFound;
            };
            ops.renameFile = [&](const QByteArray &from, const QByteArray &to) {
                if(!fs.contains(from) || fs.contains(to)) return false;
                fs.insert(to, fs.take(from));
                return true;
            };
            ops.unlinkFile = [&](const QByteArray &p) { return fs.remove(p) > 0; };
            const auto fin = SftpUploadPolicy::finalizeStagedUpload("/dst/.f.fosterm-c3.part", "/dst/f", false, ops);
            check(fin.code == -999 && fin.status == SftpUploadPolicy::SftpStageFinalizeStatus::Aborted,
                  "P1-1: cancel after backup move returns Aborted (-999) after rollback");
            check(fs.value("/dst/f") == "ORIG" && fs.size() == 1,
                  "P1-1: cancel after backup move rolls back original file intact");
        }

        // 16. Regression Round-6 P1-2: Target becomes directory between first stat & backup swap,
        //     OR even right after moving to .bak -> MUST detect directory and roll back!
        {
            // 16a. Target becomes directory after first rename fails -> re-stat catches it before backup rename
            int statCalls = 0;
            int renameCalls = 0;
            SftpUploadPolicy::SftpStageOps ops;
            ops.statState = [&](const QByteArray &) {
                statCalls++;
                return (statCalls == 1) ? SftpUploadPolicy::SftpStatState::Exists
                                        : SftpUploadPolicy::SftpStatState::ExistsDirectory;
            };
            ops.renameFile = [&](const QByteArray &, const QByteArray &) {
                renameCalls++;
                return false; // direct rename fails
            };
            ops.unlinkFile = [](const QByteArray &) { return true; };
            const auto fin = SftpUploadPolicy::finalizeStagedUpload("/dst/.d.fosterm-d1.part", "/dst/d", false, ops);
            check(fin.code == -1 && fin.status == SftpUploadPolicy::SftpStageFinalizeStatus::TargetIsDirectory,
                  "P1-2: re-stat after direct rename failure detects directory before backup swap");
            check(renameCalls == 1, "P1-2: directory is never moved to .bak when re-stat detects it");
        }
        {
            // 16b. Target becomes directory right between st2 and rename(final, backup) -> backup stat catches & rolls back!
            QHash<QByteArray, QByteArray> fs;
            fs.insert("/dst/d", "DIR_ENTRY");
            fs.insert("/dst/.d.fosterm-d2.part", "FILE_DATA");
            SftpUploadPolicy::SftpStageOps ops;
            ops.statState = [&](const QByteArray &p) {
                if(p == "/dst/.d.fosterm-d2.part.bak") {
                    return SftpUploadPolicy::SftpStatState::ExistsDirectory;
                }
                return fs.contains(p) ? SftpUploadPolicy::SftpStatState::Exists
                                      : SftpUploadPolicy::SftpStatState::NotFound;
            };
            ops.renameFile = [&](const QByteArray &from, const QByteArray &to) {
                if(!fs.contains(from) || fs.contains(to)) return false;
                fs.insert(to, fs.take(from));
                return true;
            };
            ops.unlinkFile = [&](const QByteArray &p) { return fs.remove(p) > 0; };
            const auto fin = SftpUploadPolicy::finalizeStagedUpload("/dst/.d.fosterm-d2.part", "/dst/d", false, ops);
            check(fin.code == -1 && fin.status == SftpUploadPolicy::SftpStageFinalizeStatus::TargetIsDirectory,
                  "P1-2: backup stat detects directory and returns TargetIsDirectory");
            check(fs.value("/dst/d") == "DIR_ENTRY" && fs.size() == 1,
                  "P1-2: directory is rolled back to original path and temp is cleaned up");
        }

        // Data arrival alone cannot signal a successful flush and close.
        check(SftpUploadPolicy::downloadProgress(25, 100) == 25
                  && SftpUploadPolicy::downloadProgress(100, 100) == 99
                  && SftpUploadPolicy::downloadProgress(125, 100) == 99,
              "Download progress reserves completion until final verification");
        check(!SftpUploadPolicy::downloadSizeMatches(19, 20)
                  && !SftpUploadPolicy::downloadSizeMatches(21, 20)
                  && SftpUploadPolicy::downloadSizeMatches(20, 20)
                  && SftpUploadPolicy::downloadSizeMatches(0, 0)
                  && SftpUploadPolicy::downloadSizeMatches(20, -1),
              "Download completion rejects premature EOF and oversized resumes, accepts unknown size");

        // 17. Stale keepalive error filtering: never surface libssh keepalive denial as an SFTP transfer error
        {
            check(SftpUploadPolicy::sanitizeSshFallbackError(
                      QStringLiteral("Global request keepalive@openssh.com failed")).isEmpty(),
                  "Keepalive global-request denial is filtered out of SFTP fallback error");
            check(SftpUploadPolicy::sanitizeSshFallbackError(
                      QStringLiteral("  Global request KEEPALIVE@OPENSSH.COM failed  ")).isEmpty(),
                  "Keepalive denial filtering is case-insensitive and trims whitespace");
            check(SftpUploadPolicy::sanitizeSshFallbackError(QStringLiteral("   ")).isEmpty(),
                  "Whitespace-only SSH error returns empty string");
            check(SftpUploadPolicy::sanitizeSshFallbackError(
                      QStringLiteral("Socket error: disconnected")) == QStringLiteral("Socket error: disconnected"),
                  "Genuine SSH transport errors are preserved intact");
        }

        // 18. Transfer progress text formatting (determinate, compact, and unknown-size downloads)
        {
            const QString fullWithSpeed = SftpUploadPolicy::formatTransferProgressText(
                45, 5 * 1024 * 1024, 10 * 1024 * 1024, 2.5 * 1024.0 * 1024.0, false);
            check(fullWithSpeed.contains(QStringLiteral("45%"))
                      && fullWithSpeed.contains(QStringLiteral("5.00 MB / 10.0 MB"))
                      && fullWithSpeed.contains(QStringLiteral("2.5 MB/s"))
                      && fullWithSpeed.contains(QStringLiteral("ETA 2s")),
                  "Progress text includes percentage, transferred/total bytes, speed, and ETA");

            const QString compactWithEta = SftpUploadPolicy::formatTransferProgressText(
                50, 50 * 1024 * 1024, 100 * 1024 * 1024, 512.0 * 1024.0, true, 1024.0 * 1024.0);
            check(compactWithEta.contains(QStringLiteral("50%"))
                      && compactWithEta.contains(QStringLiteral("512.0 KB/s"))
                      && compactWithEta.contains(QStringLiteral("ETA 50s")),
                  "Compact progress text uses smoothed ETA speed when supplied");

            check(SftpUploadPolicy::formatTransferEta(65 * 1024, 1024.0) == QStringLiteral("1m 05s")
                      && SftpUploadPolicy::formatTransferEta(7380 * 1024, 1024.0) == QStringLiteral("2h 03m")
                      && SftpUploadPolicy::formatTransferEta(100LL * 3600LL * 1024LL, 1024.0) == QStringLiteral(">99h")
                      && SftpUploadPolicy::formatTransferEta(0, 1024.0).isEmpty()
                      && SftpUploadPolicy::formatTransferEta(1024, 0.0).isEmpty(),
                  "ETA formatting handles seconds, minutes, hours, overflow cap, and zero/stalled edge cases");

            const double ema1 = SftpUploadPolicy::updateSmoothedSpeed(-1.0, 4000.0);
            const double ema2 = SftpUploadPolicy::updateSmoothedSpeed(ema1, 2000.0);
            check(ema1 == 4000.0 && ema2 == 3500.0,
                  "EMA speed smoothing initializes from first sample and dampens subsequent spikes");

            const QString finishedNoEta = SftpUploadPolicy::formatTransferProgressText(
                100, 10 * 1024 * 1024, 10 * 1024 * 1024, 2.5 * 1024.0 * 1024.0, false);
            check(!finishedNoEta.contains(QStringLiteral("ETA")),
                  "Completed transfer omits ETA");

            const QString compactNoSpeed = SftpUploadPolicy::formatTransferProgressText(
                12, 1024, 8192, -1.0, true);
            check(compactNoSpeed == QStringLiteral("12%"),
                  "Compact progress before speed tick still displays percentage");

            const QString unknownTotal = SftpUploadPolicy::formatTransferProgressText(
                0, 3 * 1024 * 1024, -1, 512.0 * 1024.0, false);
            check(!unknownTotal.contains(QStringLiteral("%"))
                      && !unknownTotal.contains(QStringLiteral("ETA"))
                      && unknownTotal.contains(QStringLiteral("3.00 MB"))
                      && unknownTotal.contains(QStringLiteral("512.0 KB/s")),
                  "Unknown-size download displays transferred bytes and speed without bogus 0% or ETA");

            const QString clamped = SftpUploadPolicy::formatTransferProgressText(
                150, -1, 0, -1.0, false);
            check(clamped == QStringLiteral("100%"),
                  "Progress percentage is clamped to [0, 100]");
        }

        // 19. Dialog centering inside SFTP panel bounds (right/left sidebar, wide tab, and screen clamping)
        {
            const QRect screen(0, 0, 1920, 1080);

            // Right-side SFTP sidebar (320px wide) with 280x220 dialog -> strictly inside SFTP box, NOT main window center (960)
            const QRect rightSidebar(1600, 100, 320, 900);
            const QPoint pRight = SftpUploadPolicy::computeCenteredDialogPos(rightSidebar, QSize(280, 220), screen);
            const QRect rRight(pRight, QSize(280, 220));
            check(rRight.left() >= rightSidebar.left() && rRight.right() <= rightSidebar.right(),
                  "Right sidebar dialog stays horizontally inside SFTP panel bounds");
            check(rRight.top() >= rightSidebar.top() && rRight.bottom() <= rightSidebar.bottom(),
                  "Right sidebar dialog stays vertically inside SFTP panel bounds");
            check(rRight.center() == rightSidebar.center(),
                  "Right sidebar dialog centers on SFTP panel rather than main window");

            // Left-side SFTP sidebar near left screen edge with dialog wider than sidebar -> clamped inside screen
            const QRect leftSidebar(0, 80, 220, 800);
            const QPoint pLeft = SftpUploadPolicy::computeCenteredDialogPos(leftSidebar, QSize(300, 200), screen);
            check(pLeft.x() == screen.left(),
                  "Wide dialog over left-edge SFTP sidebar clamps cleanly to screen left");

            // Right-edge sidebar with dialog wider than sidebar -> clamped inside screen right edge
            const QRect edgeRight(1700, 80, 220, 800);
            const QPoint pEdgeRight = SftpUploadPolicy::computeCenteredDialogPos(edgeRight, QSize(300, 200), screen);
            check(pEdgeRight.x() + 300 - 1 == screen.right(),
                  "Wide dialog over right-edge SFTP sidebar clamps cleanly to screen right");

            // Wide standalone SFTP tab -> centered on SFTP widget
            const QRect standaloneTab(200, 120, 1200, 760);
            const QPoint pTab = SftpUploadPolicy::computeCenteredDialogPos(standaloneTab, QSize(460, 260), screen);
            check(QRect(pTab, QSize(460, 260)).center() == standaloneTab.center(),
                  "Standalone SFTP tab dialog centers on SFTP panel");
        }

        // 20. SFTP download path-traversal protection
        {
            check(SftpUploadPolicy::isSafeSinglePathSegment(QStringLiteral("report.log")),
                  "Normal single filename is safe");
            check(!SftpUploadPolicy::isSafeSinglePathSegment(QStringLiteral("..")),
                  "Parent reference is rejected");
            check(!SftpUploadPolicy::isSafeSinglePathSegment(QStringLiteral("../evil.txt")),
                  "Slash traversal in filename is rejected");
            check(!SftpUploadPolicy::isSafeSinglePathSegment(QStringLiteral("..\\evil.txt")),
                  "Backslash traversal in filename is rejected");
            check(!SftpUploadPolicy::isSafeSinglePathSegment(QStringLiteral("C:evil.txt")),
                  "Drive colon in filename is rejected");

            QString resolved;
            check(SftpUploadPolicy::resolvePathWithinDir(QStringLiteral("C:/downloads"), QStringLiteral("./sub/file.txt"), &resolved)
                  && resolved == QStringLiteral("C:/downloads/sub/file.txt"),
                  "Nested relative path stays inside base directory");
            check(!SftpUploadPolicy::resolvePathWithinDir(QStringLiteral("C:/downloads"), QStringLiteral("../escape.txt"), &resolved),
                  "Relative parent traversal rejected");
            check(!SftpUploadPolicy::resolvePathWithinDir(QStringLiteral("C:/downloads"), QStringLiteral("sub/../../escape.txt"), &resolved),
                  "Nested parent traversal rejected");
            check(!SftpUploadPolicy::resolvePathWithinDir(QStringLiteral("C:/downloads"), QStringLiteral("/etc/passwd"), &resolved),
                  "Absolute path rejected");

            QTemporaryDir dlTmp;
            check(dlTmp.isValid(), "Temp dir for download traversal batch");
            SftpUploadCandidate good;
            good.fileName = QStringLiteral("ok.txt");
            good.size = 10;
            SftpUploadCandidate evil;
            evil.fileName = QStringLiteral("../escape.txt");
            evil.size = 10;
            SftpUploadPlanResult dlRes = SftpUploadPolicy::resolveDownloadBatch(
                QStringLiteral("/remote"), dlTmp.path(), {good, evil},
                [](const SftpUploadCandidate &, const SftpRemoteEntry &, int) {
                    return SftpConflictChoice{SftpConflictAction::Overwrite, false};
                });
            check(dlRes.tasks.size() == 1 && dlRes.tasks.at(0).remotePath == QStringLiteral("/remote/ok.txt"),
                  "resolveDownloadBatch drops path-traversal candidates");
        }
    }

    std::printf("test_sftp_upload: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
