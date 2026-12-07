#include "secret-store.hpp"

#ifdef _WIN32
#include <windows.h>
#include <wincrypt.h>
#endif

namespace SecretStore {

QString encrypt(const QString &plain)
{
	if (plain.isEmpty())
		return QString();
#ifdef _WIN32
	const QByteArray in = plain.toUtf8();
	DATA_BLOB src{static_cast<DWORD>(in.size()), reinterpret_cast<BYTE *>(const_cast<char *>(in.data()))};
	DATA_BLOB out{};
	if (!CryptProtectData(&src, L"EVO TV Playout secret", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out))
		return QString();
	QByteArray blob(reinterpret_cast<const char *>(out.pbData), static_cast<int>(out.cbData));
	LocalFree(out.pbData);
	return QString::fromLatin1(blob.toBase64());
#else
	return QString();
#endif
}

QString decrypt(const QString &base64Blob)
{
	if (base64Blob.isEmpty())
		return QString();
#ifdef _WIN32
	QByteArray blob = QByteArray::fromBase64(base64Blob.toLatin1());
	DATA_BLOB src{static_cast<DWORD>(blob.size()), reinterpret_cast<BYTE *>(blob.data())};
	DATA_BLOB out{};
	if (!CryptUnprotectData(&src, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out))
		return QString();
	QString plain = QString::fromUtf8(reinterpret_cast<const char *>(out.pbData), static_cast<int>(out.cbData));
	SecureZeroMemory(out.pbData, out.cbData);
	LocalFree(out.pbData);
	return plain;
#else
	return QString();
#endif
}

} // namespace SecretStore
