#include <QCoreApplication>
#include <QFile>
#include <QTemporaryDir>
#include <cstdio>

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
    std::puts("test_session_security: PASS");
    return 0;
}
