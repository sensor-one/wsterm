#include "qwocredentialstore.h"
#include "qkxsetting.h"

#include <QJsonDocument>
#include <QSettings>
#include <QUuid>

#if defined(Q_OS_WIN)
#include <qt_windows.h>
#include <wincrypt.h>
#elif defined(Q_OS_MACOS)
#include <Security/Security.h>
#elif defined(HAVE_LIBSECRET)
#undef signals
#include <libsecret/secret.h>
#endif

namespace {

#ifdef Q_OS_WIN
const QString prefix = QStringLiteral("dpapi-v1:");

bool transform(const QString &key, const QByteArray &input, QByteArray *output, bool protect)
{
    QByteArray context = ("FOSTerm/" + key).toUtf8();
    DATA_BLOB data = {DWORD(input.size()), reinterpret_cast<BYTE*>(const_cast<char*>(input.constData()))};
    DATA_BLOB entropy = {DWORD(context.size()), reinterpret_cast<BYTE*>(context.data())};
    DATA_BLOB result = {};
    const BOOL ok = protect
        ? CryptProtectData(&data, nullptr, &entropy, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &result)
        : CryptUnprotectData(&data, nullptr, &entropy, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &result);
    if(!ok) {
        return false;
    }
    *output = QByteArray(reinterpret_cast<const char*>(result.pbData), int(result.cbData));
    SecureZeroMemory(result.pbData, result.cbData);
    LocalFree(result.pbData);
    return true;
}

bool unsealLegacyDpapi(const QString &stored, QByteArray *plain)
{
    static const QString legacyPrefix = QStringLiteral("dpapi:");
    if(!stored.startsWith(legacyPrefix)) {
        return false;
    }
    const QByteArray input = QByteArray::fromBase64(stored.mid(legacyPrefix.size()).toLatin1());
    if(input.isEmpty()) {
        return false;
    }
    DATA_BLOB data = {DWORD(input.size()), reinterpret_cast<BYTE*>(const_cast<char*>(input.constData()))};
    DATA_BLOB result = {};
    if(!CryptUnprotectData(&data, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &result)) {
        return false;
    }
    *plain = QByteArray(reinterpret_cast<const char*>(result.pbData), int(result.cbData));
    SecureZeroMemory(result.pbData, result.cbData);
    LocalFree(result.pbData);
    return true;
}
#else
const QString prefix = QStringLiteral("keyring-v1:");

bool keyring(const QByteArray &account, QByteArray *data, bool store)
{
#if defined(Q_OS_MACOS)
    CFMutableDictionaryRef query = CFDictionaryCreateMutable(nullptr, 0,
        &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFStringRef id = CFStringCreateWithCString(nullptr, account.constData(), kCFStringEncodingUTF8);
    CFDictionarySetValue(query, kSecClass, kSecClassGenericPassword);
    CFDictionarySetValue(query, kSecAttrService, CFSTR("FOSTerm"));
    CFDictionarySetValue(query, kSecAttrAccount, id);
    CFRelease(id);
    OSStatus status;
    if(store) {
        CFDataRef value = CFDataCreate(nullptr, reinterpret_cast<const UInt8*>(data->constData()), data->size());
        CFMutableDictionaryRef attrs = CFDictionaryCreateMutable(nullptr, 0,
            &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
        CFDictionarySetValue(attrs, kSecValueData, value);
        status = SecItemUpdate(query, attrs);
        if(status == errSecItemNotFound) {
            CFDictionarySetValue(query, kSecValueData, value);
            status = SecItemAdd(query, nullptr);
        }
        CFRelease(attrs);
        CFRelease(value);
    }else{
        CFDictionarySetValue(query, kSecReturnData, kCFBooleanTrue);
        CFTypeRef result = nullptr;
        status = SecItemCopyMatching(query, &result);
        if(status == errSecSuccess) {
            CFDataRef value = static_cast<CFDataRef>(result);
            *data = QByteArray(reinterpret_cast<const char*>(CFDataGetBytePtr(value)), CFDataGetLength(value));
            CFRelease(result);
        }
    }
    CFRelease(query);
    return status == errSecSuccess;
#elif defined(HAVE_LIBSECRET)
    static const SecretSchema schema = {
        "org.fosterm.Credentials", SECRET_SCHEMA_NONE,
        {{"account", SECRET_SCHEMA_ATTRIBUTE_STRING}, {nullptr, SECRET_SCHEMA_ATTRIBUTE_STRING}}
    };
    if(store) {
        return secret_password_store_sync(&schema, SECRET_COLLECTION_DEFAULT, "FOSTerm",
            data->constData(), nullptr, nullptr, "account", account.constData(), nullptr);
    }
    gchar *secret = secret_password_lookup_sync(&schema, nullptr, nullptr, "account", account.constData(), nullptr);
    if(!secret) {
        return false;
    }
    *data = QByteArray(secret);
    secret_password_free(secret);
    return true;
#else
    Q_UNUSED(account);
    Q_UNUSED(data);
    Q_UNUSED(store);
    return false;
#endif
}
#endif

bool unseal(const QString &key, const QString &stored, QByteArray *plain)
{
    if(!stored.startsWith(prefix)) {
        return false;
    }
    const QByteArray token = stored.mid(prefix.size()).toLatin1();
#ifdef Q_OS_WIN
    return transform(key, QByteArray::fromBase64(token), plain, false);
#else
    return !QUuid(QString::fromLatin1(token)).isNull() && keyring(key.toUtf8() + '/' + token, plain, false);
#endif
}

bool persist(QSettings &settings, const QString &key, const QByteArray &json)
{
    if(!settings.isWritable() || !QJsonDocument::fromJson(json).isArray()) {
        return false;
    }
#ifdef Q_OS_WIN
    QByteArray blob;
    if(!transform(key, json, &blob, true)) {
        return false;
    }
    const QString stored = prefix + QString::fromLatin1(blob.toBase64());
#else
    const QString old = settings.value(key).toString();
    const QString id = old.startsWith(prefix) ? old.mid(prefix.size()) : QUuid::createUuid().toString();
    QByteArray data = json;
    if(QUuid(id).isNull() || !keyring((key + '/' + id).toUtf8(), &data, true)) {
        return false;
    }
    const QString stored = prefix + id;
#endif
    // Verify the protected copy before replacing a legacy value in the INI file.
    QByteArray check;
    if(!unseal(key, stored, &check) || check != json) {
        return false;
    }
    settings.setValue(key, stored);
    settings.sync();
    return settings.status() == QSettings::NoError;
}

} // namespace

bool WoCredentialStore::read(const QString &key, QString *json)
{
    json->clear();
    QSettings settings(QKxSetting::applicationConfigPath(), QSettings::IniFormat);
    const QString stored = settings.value(key).toString();
    if(settings.status() != QSettings::NoError) {
        return false;
    }
    if(stored.isEmpty()) {
        return true;
    }
    QByteArray plain;
    if(stored.trimmed().startsWith('[')) {
        plain = stored.toUtf8();
        if(!persist(settings, key, plain)) {
            return false;
        }
#ifdef Q_OS_WIN
    }else if(stored.startsWith(QStringLiteral("dpapi:"))) {
        if(!unsealLegacyDpapi(stored, &plain) || !QJsonDocument::fromJson(plain).isArray()
           || !persist(settings, key, plain)) {
            return false;
        }
#endif
    }else if(!unseal(key, stored, &plain) || !QJsonDocument::fromJson(plain).isArray()) {
        return false;
    }
    *json = QString::fromUtf8(plain);
    return true;
}

bool WoCredentialStore::write(const QString &key, const QString &json)
{
    // A different Windows user, locked keyring or corrupt blob must not turn into an empty list.
    QString previous;
    if(!read(key, &previous)) {
        return false;
    }
    QSettings settings(QKxSetting::applicationConfigPath(), QSettings::IniFormat);
    return persist(settings, key, json.toUtf8());
}
