#pragma once

#include <QString>

namespace WoCredentialStore {
// Read also migrates the old JSON value. On failure no plaintext fallback is used.
bool read(const QString &key, QString *json);
bool write(const QString &key, const QString &json);
}
