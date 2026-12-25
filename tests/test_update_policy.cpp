#include "qwoupdatepolicy.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <cstdio>

static int g_failures = 0;

#define EXPECT_TRUE(cond, msg) \
    do { \
        if(!(cond)) { \
            std::fprintf(stderr, "FAIL: %s (%s:%d)\n", (msg), __FILE__, __LINE__); \
            ++g_failures; \
        } \
    } while(0)

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);

    // 1. Version normalization and comparison
    EXPECT_TRUE(QWoUpdatePolicy::normalizeVersion("v0.1.10") == "0.1.10", "strip leading v");
    EXPECT_TRUE(QWoUpdatePolicy::normalizeVersion(" V1.2.3-rc1 ") == "1.2.3", "strip V and suffix");
    EXPECT_TRUE(QWoUpdatePolicy::compareVersions("0.1.9", "0.1.10") < 0, "0.1.9 < 0.1.10");
    EXPECT_TRUE(QWoUpdatePolicy::compareVersions("0.1.10", "v0.1.10") == 0, "0.1.10 == v0.1.10");
    EXPECT_TRUE(QWoUpdatePolicy::compareVersions("0.2.0", "0.1.99") > 0, "0.2.0 > 0.1.99");
    EXPECT_TRUE(QWoUpdatePolicy::compareVersions("1.0", "1.0.0") == 0, "1.0 == 1.0.0");

    // 2. Manifest URL resolution
    EXPECT_TRUE(QWoUpdatePolicy::resolveManifestUrl("http://10.190.167.117:8081/pool/fosterm")
                == "http://10.190.167.117:8081/pool/fosterm/latest.json",
                "directory url appends /latest.json");
    EXPECT_TRUE(QWoUpdatePolicy::resolveManifestUrl("http://10.190.167.117:8081/pool/fosterm/")
                == "http://10.190.167.117:8081/pool/fosterm/latest.json",
                "directory url with slash appends latest.json");
    EXPECT_TRUE(QWoUpdatePolicy::resolveManifestUrl("http://10.190.167.117:8081/pool/fosterm/custom.json")
                == "http://10.190.167.117:8081/pool/fosterm/custom.json",
                "explicit json url preserved");
    EXPECT_TRUE(QWoUpdatePolicy::resolveManifestUrl("10.190.167.117:8081/pool/fosterm")
                == "http://10.190.167.117:8081/pool/fosterm/latest.json",
                "missing scheme defaults to http");

    // 3. Relative and absolute package URL resolution
    const QString manifestUrl = "http://10.190.167.117:8081/pool/fosterm/latest.json";
    EXPECT_TRUE(QWoUpdatePolicy::resolvePackageUrl(manifestUrl, "FOSTerm-v0.1.11-win64-portable.zip")
                == "http://10.190.167.117:8081/pool/fosterm/FOSTerm-v0.1.11-win64-portable.zip",
                "relative package_url resolved against manifest");
    EXPECT_TRUE(QWoUpdatePolicy::resolvePackageUrl(manifestUrl, "http://10.1.2.3/pkg.zip")
                == "http://10.1.2.3/pkg.zip",
                "absolute package_url preserved");

    // 4. Parse manifest JSON with UTF-8 BOM and array changelog
    {
        QByteArray json = "\xEF\xBB\xBF"
            "{"
            "  \"version\": \"v0.1.11\","
            "  \"release_date\": \"2026-12-25\","
            "  \"package_url\": \"FOSTerm-v0.1.11-win64-portable.zip\","
            "  \"sha256\": \"ABCDEF0123456789\","
            "  \"size\": 41562191,"
            "  \"changelog\": [\"Add intranet updater\", \"Fix SFTP progress\"]"
            "}";
        QWoUpdatePolicy::UpdateManifest m;
        QString err;
        EXPECT_TRUE(QWoUpdatePolicy::parseManifestJson(json, manifestUrl, "0.1.10", &m, &err),
                    "parse valid manifest with BOM");
        EXPECT_TRUE(m.version == "0.1.11", "manifest version normalized");
        EXPECT_TRUE(m.releaseDate == "2026-12-25", "manifest release date");
        EXPECT_TRUE(m.packageUrl == "http://10.190.167.117:8081/pool/fosterm/FOSTerm-v0.1.11-win64-portable.zip",
                    "manifest packageUrl resolved");
        EXPECT_TRUE(m.sha256 == "abcdef0123456789", "manifest sha256 lowercased");
        EXPECT_TRUE(m.sizeBytes == 41562191, "manifest size parsed");
        EXPECT_TRUE(m.changelogText == "- Add intranet updater\n- Fix SFTP progress",
                    "manifest changelog formatted");
    }

    // 5. Parse multi-version history merging only versions newer than currentVersion
    {
        QByteArray json =
            "{"
            "  \"version\": \"0.1.12\","
            "  \"package_url\": \"FOSTerm-v0.1.12-win64-portable.zip\","
            "  \"history\": ["
            "    {\"version\": \"0.1.12\", \"release_date\": \"2026-12-28\", \"changelog\": [\"Feature C\"]},"
            "    {\"version\": \"0.1.11\", \"release_date\": \"2026-12-25\", \"changelog\": [\"Feature B\"]},"
            "    {\"version\": \"0.1.10\", \"release_date\": \"2026-12-24\", \"changelog\": [\"Old A\"]}"
            "  ]"
            "}";
        QWoUpdatePolicy::UpdateManifest m;
        EXPECT_TRUE(QWoUpdatePolicy::parseManifestJson(json, manifestUrl, "0.1.10", &m),
                    "parse multi-version history");
        EXPECT_TRUE(m.changelogText.contains("v0.1.12 (2026-12-28)")
                    && m.changelogText.contains("Feature C")
                    && m.changelogText.contains("v0.1.11 (2026-12-25)")
                    && m.changelogText.contains("Feature B")
                    && !m.changelogText.contains("Old A"),
                    "history includes only versions newer than current");
    }

    // 6. Reject malformed manifest and non-HTTP/HTTPS schemes
    {
        QWoUpdatePolicy::UpdateManifest m;
        QString err;
        EXPECT_TRUE(!QWoUpdatePolicy::parseManifestJson("{\"version\":\"bad\"}", manifestUrl, "0.1.10", &m, &err),
                    "reject invalid version / missing package_url");
        EXPECT_TRUE(QWoUpdatePolicy::resolveManifestUrl("file:///etc/passwd").isEmpty(),
                    "reject file:// manifest URL");
        EXPECT_TRUE(QWoUpdatePolicy::resolvePackageUrl(manifestUrl, "file:///C:/evil.exe").isEmpty(),
                    "reject file:// package URL");
        EXPECT_TRUE(QWoUpdatePolicy::resolvePackageUrl(manifestUrl, "javascript:alert(1)").isEmpty(),
                    "reject javascript: package URL");

        // History entries newer than manifest version must be excluded
        QByteArray histJson =
            "{"
            "  \"version\": \"0.1.11\","
            "  \"package_url\": \"FOSTerm-v0.1.11-win64-portable.zip\","
            "  \"history\": ["
            "    {\"version\": \"0.1.12\", \"release_date\": \"2026-12-28\", \"changelog\": [\"Future X\"]},"
            "    {\"version\": \"0.1.11\", \"release_date\": \"2026-12-25\", \"changelog\": [\"Current Y\"]}"
            "  ]"
            "}";
        QWoUpdatePolicy::UpdateManifest mHist;
        EXPECT_TRUE(QWoUpdatePolicy::parseManifestJson(histJson, manifestUrl, "0.1.10", &mHist),
                    "parse manifest with future history entry");
        EXPECT_TRUE(mHist.changelogText.contains("Current Y") && !mHist.changelogText.contains("Future X"),
                    "history excludes versions newer than manifest version");
    }

    // 7. Read update.json from sibling root folder
    {
        QTemporaryDir tmp;
        EXPECT_TRUE(tmp.isValid(), "temp dir valid");
        const QString binDir = QDir(tmp.path()).filePath("bin");
        EXPECT_TRUE(QDir().mkpath(binDir), "create bin dir");
        QFile cfg(QDir(tmp.path()).filePath("update.json"));
        EXPECT_TRUE(cfg.open(QIODevice::WriteOnly | QIODevice::Truncate), "write update.json");
        cfg.write("{\"update_url\": \"http://10.0.0.5:8081/pool/fosterm/\"}");
        cfg.close();
        EXPECT_TRUE(QWoUpdatePolicy::readFeedUrlFromConfigFile(binDir)
                    == "http://10.0.0.5:8081/pool/fosterm/",
                    "read update.json from parent root");
    }

    if(g_failures > 0) {
        std::fprintf(stderr, "test_update_policy: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("test_update_policy: ALL PASSED\n");
    return 0;
}
