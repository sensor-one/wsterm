#include <QCoreApplication>
#include <QFile>
#include <QTemporaryDir>
#include <cstdio>
#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include "qkxsetting.h"
#include "qwocredentialstore.h"
#include "qwowebbrowserwidget.h"

#define CHECK(expr) do { if(!(expr)) { std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #expr); return 1; } } while(0)

int main(int argc, char **argv)
{
    QTemporaryDir tmp;
    CHECK(tmp.isValid());
    CHECK(qputenv("APP_DATA_PATH", tmp.path().toUtf8()));
    QCoreApplication app(argc, argv);
    CHECK(QDir(QKxSetting::applicationDataPath()) == QDir(tmp.path()));
    const QString key = "credentials/passwords";
    const QString combos = "credentials/combos";
    const QString original = QString::fromUtf8(R"([{"password":"SampleSecret123中文"}])");
    QString value;
    CHECK(WoCredentialStore::read(key, &value) && value.isEmpty());
    QKxSetting::setValue(key, original);
    CHECK(WoCredentialStore::read(key, &value) && value == original);
    CHECK(WoCredentialStore::write(combos, original));
    CHECK(WoCredentialStore::read(combos, &value) && value == original);
    QFile config(QKxSetting::applicationConfigPath());
    CHECK(config.open(QIODevice::ReadOnly));
    const QByteArray bytes = config.readAll();
    CHECK(bytes.contains("dpapi-v1:") && !bytes.contains("SampleSecret123"));
    config.close();

    const QString protectedData = QKxSetting::value(key).toString();
    QKxSetting::setValue(combos, protectedData);
    CHECK(!WoCredentialStore::read(combos, &value) && value.isEmpty());
    CHECK(!WoCredentialStore::write(combos, "[]"));
    CHECK(QKxSetting::value(combos).toString() == protectedData);
    CHECK(WoCredentialStore::write(key, "[]"));
    CHECK(WoCredentialStore::read(key, &value) && value == "[]");
    QKxSetting::setValue(key, "[invalid");
    CHECK(!WoCredentialStore::read(key, &value) && QKxSetting::value(key) == "[invalid");

    WoWebBrowserUtil::CertificateException allowed;
    const QByteArray digest(32, 'a');
    CHECK(!allowed.matches(QUrl("https://router/"), digest));
    allowed.url = QUrl("https://router:443/login");
    allowed.sha256 = digest;
    CHECK(allowed.matches(QUrl("https://router/admin"), digest));
    CHECK(!allowed.matches(QUrl("https://router.evil.invalid/"), digest));
    CHECK(!allowed.matches(QUrl("http://router/"), digest));
    CHECK(!allowed.matches(QUrl("https://router:8443/"), digest));
    CHECK(!allowed.matches(QUrl("https://router/"), QByteArray(32, 'b')));
    CHECK(!allowed.matches(QUrl("https://router/"), {}));

    // Independent FOSTerm data directory: one-time safe migration from legacy aoyiduo/woterm/fosterm
    {
        auto writeFile = [](const QString &path, const QByteArray &data) -> bool {
            QDir().mkpath(QFileInfo(path).absolutePath());
            QFile f(path);
            if(!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                return false;
            }
            return f.write(data) == data.size();
        };
        auto readFile = [](const QString &path) -> QByteArray {
            QFile f(path);
            return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
        };

        const QString migRoot = tmp.path() + "/mig_test";
        const QString legacyEmpty = migRoot + "/legacy_empty";
        const QString legacyValid = migRoot + "/aoyiduo/woterm/fosterm";
        const QString targetFresh = migRoot + "/FOSTerm";
        const QString targetExisting = migRoot + "/FOSTerm_existing";

        CHECK(!QKxSetting::migrateLegacyDataDir(migRoot + "/nonexistent", targetFresh));
        CHECK(QDir().mkpath(legacyEmpty));
        CHECK(!QKxSetting::migrateLegacyDataDir(legacyEmpty, targetFresh));

        // A lone session database is a valid legacy profile.
        const QString dbOnly = migRoot + "/db_only";
        const QString dbTarget = migRoot + "/db_target";
        CHECK(writeFile(dbOnly + "/server.db", "ONLY_DB"));
        CHECK(QDir().mkpath(dbTarget));
        CHECK(QKxSetting::migrateLegacyDataDir(dbOnly, dbTarget));
        CHECK(readFile(dbTarget + "/server.db") == "ONLY_DB");

        const QString occupied = migRoot + "/occupied";
        CHECK(writeFile(occupied + "/custom.txt", "keep"));
        CHECK(!QKxSetting::migrateLegacyDataDir(dbOnly, occupied));
        CHECK(readFile(occupied + "/custom.txt") == "keep");
        CHECK(!QFile::exists(occupied + "/server.db"));
        CHECK(!QKxSetting::migrateLegacyDataDir(dbOnly, dbOnly + "/nested"));
        CHECK(!QFile::exists(dbOnly + "/nested"));

        const QString marked = migRoot + "/marked";
        CHECK(writeFile(marked + "/.migrated_from_legacy", "done"));
        CHECK(!QKxSetting::migrateLegacyDataDir(dbOnly, marked));
        CHECK(!QFile::exists(marked + "/server.db"));

        CHECK(writeFile(legacyValid + "/fosterm.cfg", "theme=dige-black\n"));
        CHECK(writeFile(legacyValid + "/server.db", "SQLITE_DEMO_DATA"));
        CHECK(writeFile(legacyValid + "/command_history.json", "[\"ls -la\"]"));
        CHECK(writeFile(legacyValid + "/keytab/custom.keytab", "key Return : \"\\r\""));
        CHECK(writeFile(legacyValid + "/trace.log", "transient log"));
        CHECK(writeFile(legacyValid + "/sftpCache/tmp.bin", "cache"));
        CHECK(writeFile(legacyValid + "/webview2/cache.dat", "wv2"));

#ifdef Q_OS_WIN
        // Refuse to publish even a partial profile if a nested file or the DB is locked.
        for(const QString &name : {QStringLiteral("keytab/custom.keytab"), QStringLiteral("server.db")}) {
            const QString path = QDir::toNativeSeparators(legacyValid + "/" + name);
            HANDLE locked = CreateFileW(reinterpret_cast<LPCWSTR>(path.utf16()), GENERIC_READ, 0,
                                        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            CHECK(locked != INVALID_HANDLE_VALUE);
            const bool migrated = QKxSetting::migrateLegacyDataDir(legacyValid, targetFresh);
            CloseHandle(locked);
            CHECK(!migrated);
            CHECK(!QFile::exists(targetFresh));
            CHECK(!QFile::exists(targetFresh + ".migration.lock"));
            CHECK(QDir(migRoot).entryList({"FOSTerm.migrate-*"}, QDir::Dirs | QDir::Hidden).isEmpty());
            CHECK(readFile(legacyValid + "/server.db") == "SQLITE_DEMO_DATA");
        }
#endif
        // A fresh attempt after the locks have been released must succeed.
        CHECK(QKxSetting::migrateLegacyDataDir(legacyValid, targetFresh));
        CHECK(readFile(targetFresh + "/fosterm.cfg") == "theme=dige-black\n");
        CHECK(readFile(targetFresh + "/server.db") == "SQLITE_DEMO_DATA");
        CHECK(readFile(targetFresh + "/command_history.json") == "[\"ls -la\"]");
        CHECK(readFile(targetFresh + "/keytab/custom.keytab") == "key Return : \"\\r\"");
        CHECK(QFile::exists(targetFresh + "/.migrated_from_legacy"));
        CHECK(!QFile::exists(targetFresh + "/trace.log"));
        CHECK(!QFile::exists(targetFresh + "/sftpCache/tmp.bin"));
        CHECK(!QFile::exists(targetFresh + "/webview2/cache.dat"));
        // Legacy directory remains untouched as a rollback backup.
        CHECK(readFile(legacyValid + "/server.db") == "SQLITE_DEMO_DATA");

        // Idempotent: second run does not overwrite updated target files.
        CHECK(writeFile(targetFresh + "/fosterm.cfg", "theme=new-custom\n"));
        CHECK(!QKxSetting::migrateLegacyDataDir(legacyValid, targetFresh));
        CHECK(readFile(targetFresh + "/fosterm.cfg") == "theme=new-custom\n");

        // Already-initialized independent directory without marker is never overwritten.
        CHECK(writeFile(targetExisting + "/fosterm.cfg", "theme=existing\n"));
        CHECK(!QKxSetting::migrateLegacyDataDir(legacyValid, targetExisting));
        CHECK(readFile(targetExisting + "/fosterm.cfg") == "theme=existing\n");
        CHECK(!QFile::exists(targetExisting + "/server.db"));
    }

    std::puts("test_session_security: PASS");
    return 0;
}
