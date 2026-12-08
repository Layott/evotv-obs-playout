#include "settings.hpp"
#include "secret-store.hpp"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QUuid>
#include <algorithm>

QString Destination::key() const
{
	return SecretStore::decrypt(keyEnc);
}

void Destination::setKey(const QString &k)
{
	const QString t = k.trimmed();
	keyEnc = SecretStore::encrypt(t);
	keyLast4 = keyEnc.isEmpty() ? QString() : t.right(4);
}

QString Settings::clockBase() const
{
	for (const Destination &d : destinations)
		if (d.enabled && !d.baseUrl.trimmed().isEmpty())
			return d.baseUrl.trimmed();
	return QString();
}

int Settings::indexOfId(const QString &id) const
{
	for (int i = 0; i < destinations.size(); ++i)
		if (destinations[i].id == id)
			return i;
	return -1;
}

static QJsonObject destToJson(const Destination &d)
{
	QJsonObject o;
	o["id"] = d.id;
	o["name"] = d.name;
	o["baseUrl"] = d.baseUrl;
	o["keyDpapi"] = d.keyEnc;
	o["keyLast4"] = d.keyLast4;
	o["enabled"] = d.enabled;
	o["sendSchedule"] = d.sendSchedule;
	o["sendNowAiring"] = d.sendNowAiring;
	o["daysAhead"] = d.daysAhead;
	o["legacy"] = d.legacy;
	if (d.legacy)
		o["streamId"] = d.legacyStreamId;
	return o;
}

static Destination destFromJson(const QJsonObject &o)
{
	Destination d;
	d.id = o["id"].toString();
	if (d.id.isEmpty())
		d.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
	d.name = o["name"].toString();
	d.baseUrl = o["baseUrl"].toString();
	d.keyEnc = o["keyDpapi"].toString();
	d.keyLast4 = o["keyLast4"].toString();
	d.enabled = o["enabled"].toBool(true);
	d.sendSchedule = o["sendSchedule"].toBool(true);
	d.sendNowAiring = o["sendNowAiring"].toBool(true);
	d.daysAhead = std::clamp(o["daysAhead"].toInt(Destination::kDefaultDays), 1, Destination::kMaxDays);
	d.legacy = o["legacy"].toBool(false);
	d.legacyStreamId = o["streamId"].toString();
	if (d.legacy)
		d.sendSchedule = false; // a legacy destination never publishes the schedule
	return d;
}

bool Settings::fromJson(const QJsonObject &o, bool *migrated)
{
	if (migrated)
		*migrated = false;
	fillerPath = o["fillerPath"].toString();
	fillerTitle = o["fillerTitle"].toString("EVO TV");
	automation = o["automation"].toBool(false);
	restartAfterCrash = o["restartAfterCrash"].toBool(true);
	startWithWindows = o["startWithWindows"].toBool(false);
	wasStreaming = o["wasStreaming"].toBool(false);
	crashStreak = std::clamp(o["crashStreak"].toInt(0), 0, 1000);
	gapMinutes = std::clamp(o["gapMinutes"].toInt(5), 1, 600);
	destinations.clear();
	if (o.contains("destinations")) {
		for (const QJsonValue &v : o["destinations"].toArray())
			if (v.isObject())
				destinations << destFromJson(v.toObject());
	} else {
		// v0.1.0: one EVO TV address, stream id and secret, with an on/off switch. Keep it working exactly as
		// before, as one destination that only reports now airing to the old endpoint.
		const QString secret = o["secretDpapi"].toString();
		const QString stream = o["streamId"].toString();
		if (!secret.isEmpty() || !stream.isEmpty()) {
			Destination d;
			d.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
			d.name = "legacy EVO TV (now airing only)";
			d.baseUrl = o["apiBase"].toString("https://api.evotv.co");
			d.keyEnc = secret;
			d.keyLast4 = QString(); // the old file never stored the last 4
			d.legacy = true;
			d.legacyStreamId = stream;
			d.sendSchedule = false;
			d.sendNowAiring = o["report"].toBool(true);
			d.enabled = true;
			destinations << d;
			if (migrated)
				*migrated = true;
		}
	}
	const QJsonObject x = o["xmltv"].toObject();
	xmltvOn = x["on"].toBool(false);
	xmltvFolder = x["folder"].toString();
	xmltvChannel = x["channel"].toString("EVO TV");
	xmltvDays = std::clamp(x["days"].toInt(Destination::kDefaultDays), 1, Destination::kMaxDays);
	return true;
}

QJsonObject Settings::toJson() const
{
	QJsonObject o;
	o["version"] = 2;
	o["fillerPath"] = fillerPath;
	o["fillerTitle"] = fillerTitle;
	QJsonArray arr;
	for (const Destination &d : destinations)
		arr.append(destToJson(d));
	o["destinations"] = arr;
	o["automation"] = automation;
	o["restartAfterCrash"] = restartAfterCrash;
	o["startWithWindows"] = startWithWindows;
	o["wasStreaming"] = wasStreaming;
	o["crashStreak"] = crashStreak;
	o["gapMinutes"] = gapMinutes;
	QJsonObject x;
	x["on"] = xmltvOn;
	x["folder"] = xmltvFolder;
	x["channel"] = xmltvChannel;
	x["days"] = xmltvDays;
	o["xmltv"] = x;
	return o;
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
	f.close();
	bool migrated = false;
	fromJson(doc.object(), &migrated);
	migratedFromV1 = migrated;
	if (migrated) {
		// Keep the v0.1.0 file next to it once, so a downgrade or a mistake can be undone.
		const QString bak = path + ".v0.1.0.bak";
		if (!QFile::exists(bak))
			QFile::copy(path, bak);
	}
	return true;
}

bool Settings::save(const QString &path) const
{
	QSaveFile f(path);
	if (!f.open(QIODevice::WriteOnly))
		return false;
	f.write(QJsonDocument(toJson()).toJson(QJsonDocument::Indented));
	return f.commit();
}
