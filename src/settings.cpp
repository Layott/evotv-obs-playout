#include "settings.hpp"
#include "secret-store.hpp"

#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <algorithm>

QString Settings::secret() const
{
	return SecretStore::decrypt(secretEnc);
}

void Settings::setSecret(const QString &s)
{
	secretEnc = SecretStore::encrypt(s);
}

bool Settings::load(const QString &path)
{
	QFile f(path);
	if (!f.open(QIODevice::ReadOnly))
		return false;
	QJsonParseError pe;
	const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &pe);
	if (!doc.isObject())
		return false; // unreadable settings: keep the defaults, and keep the file until a save
	const QJsonObject o = doc.object();
	fillerPath = o["fillerPath"].toString();
	fillerTitle = o["fillerTitle"].toString("EVO TV");
	apiBase = o["apiBase"].toString("https://api.evotv.co");
	streamId = o["streamId"].toString();
	secretEnc = o["secretDpapi"].toString();
	report = o["report"].toBool(true);
	automation = o["automation"].toBool(false);
	restartAfterCrash = o["restartAfterCrash"].toBool(true);
	startWithWindows = o["startWithWindows"].toBool(false);
	wasStreaming = o["wasStreaming"].toBool(false);
	crashStreak = std::clamp(o["crashStreak"].toInt(0), 0, 1000);
	gapMinutes = std::clamp(o["gapMinutes"].toInt(5), 1, 600);
	return true;
}

bool Settings::save(const QString &path) const
{
	QJsonObject o;
	o["fillerPath"] = fillerPath;
	o["fillerTitle"] = fillerTitle;
	o["apiBase"] = apiBase;
	o["streamId"] = streamId;
	o["secretDpapi"] = secretEnc;
	o["report"] = report;
	o["automation"] = automation;
	o["restartAfterCrash"] = restartAfterCrash;
	o["startWithWindows"] = startWithWindows;
	o["wasStreaming"] = wasStreaming;
	o["crashStreak"] = crashStreak;
	o["gapMinutes"] = gapMinutes;
	QSaveFile f(path);
	if (!f.open(QIODevice::WriteOnly))
		return false;
	f.write(QJsonDocument(o).toJson(QJsonDocument::Indented));
	return f.commit();
}
