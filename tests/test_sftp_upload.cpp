#include <QCoreApplication>
#include <QTemporaryDir>
#include <QFile>
#include <QDir>
#include <QDebug>
#include <cstdio>

#include "qwosftpuploadpolicy.h"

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

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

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

    std::printf("test_sftp_upload: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
