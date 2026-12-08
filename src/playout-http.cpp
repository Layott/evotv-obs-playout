#include "playout-http.hpp"

#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUrl>

#include <plugin-support.h>

namespace PlayoutHttp {

void send(QNetworkAccessManager &net, QObject *context, const QString &method, const QString &url, const QString &key,
	  const QByteArray &jsonBody, std::function<void(const HttpResult &)> done, int timeoutMs)
{
	QNetworkRequest req{QUrl(url)};
	req.setRawHeader("Accept", "application/json");
	req.setRawHeader("User-Agent", QByteArray("EVO TV Playout/") + PLUGIN_VERSION);
	if (!key.isEmpty())
		req.setRawHeader("Authorization", ("Bearer " + key).toUtf8());
	req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
	req.setTransferTimeout(timeoutMs);
	QNetworkReply *reply;
	if (method == "POST") {
		req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
		reply = net.post(req, jsonBody);
	} else {
		reply = net.get(req);
	}
	QObject::connect(reply, &QNetworkReply::finished, context, [reply, done]() {
		HttpResult r;
		r.status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
		r.networkError = reply->error() != QNetworkReply::NoError && r.status == 0;
		if (r.networkError)
			r.networkMessage = reply->errorString();
		r.retryAfterSec = reply->rawHeader("Retry-After").trimmed().toInt();
		r.body = reply->readAll();
		reply->deleteLater();
		done(r);
	});
}

} // namespace PlayoutHttp
