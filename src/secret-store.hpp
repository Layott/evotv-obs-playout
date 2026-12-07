#pragma once
// The playout secret is stored encrypted with Windows DPAPI (current user), never as plain text.
#include <QString>

namespace SecretStore {
// Returns base64 of the DPAPI blob, or an empty string on failure.
QString encrypt(const QString &plain);
// Returns the plain secret, or an empty string when the blob is empty or cannot be decrypted.
QString decrypt(const QString &base64Blob);
} // namespace SecretStore
