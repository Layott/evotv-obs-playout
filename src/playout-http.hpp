#pragma once
// One small HTTP helper shared by the schedule publisher, the now-airing report and "Test connection".
// The key goes in an Authorization header only; redirects are never followed (a redirect would carry the key
// to another address), the reply is handed back as plain values.
#include <QByteArray>
#include <QNetworkAccessManager>
#include <QObject>
#include <QString>
#include <functional>

struct HttpResult {
	int status = 0;            // 0 when no HTTP answer arrived
	bool networkError = false; // no answer, timeout, TLS failure
	QString networkMessage;
	int retryAfterSec = 0;
	QByteArray body;
};

namespace PlayoutHttp {
// method is "GET" or "POST". The callback runs on the calling thread, once. `context` bounds its lifetime.
void send(QNetworkAccessManager &net, QObject *context, const QString &method, const QString &url, const QString &key,
	  const QByteArray &jsonBody, std::function<void(const HttpResult &)> done, int timeoutMs = 15000);
} // namespace PlayoutHttp
