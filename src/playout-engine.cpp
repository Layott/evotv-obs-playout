#include "playout-engine.hpp"
#include "now-airing.hpp"
#include "settings.hpp"

#include <QDateTime>
#include <cstdlib>
#include <QDir>
#include <QTimeZone>
#include <QFileInfo>
#include <obs-frontend-api.h>
#include <obs-module.h>
#include <obs.hpp>


static const char *kScene = "EVO TV Playout";
static const char *kLayerNames[3] = {"EVO TV Filler", "EVO TV Player A", "EVO TV Player B"};

const char *PlayoutEngine::sceneName()
{
	return kScene;
}

static const char *u8(const QString &s, QByteArray &hold)
{
	hold = s.toUtf8();
	hold.replace('"', '\'');
	return hold.constData();
}

static long long ll(qint64 v)
{
	return static_cast<long long>(v);
}

PlayoutEngine::PlayoutEngine(Rundown *rundown, Settings *settings, NowAiring *nowAiring, QObject *parent)
	: QObject(parent), m_rd(rundown), m_settings(settings), m_now(nowAiring)
{
	m_housekeeping.setInterval(250);
	connect(&m_housekeeping, &QTimer::timeout, this, &PlayoutEngine::tick);
	m_precise.setSingleShot(true);
	m_precise.setTimerType(Qt::PreciseTimer);
	connect(&m_precise, &QTimer::timeout, this, &PlayoutEngine::tick);
	m_prerollTimer.setInterval(30);
	connect(&m_prerollTimer, &QTimer::timeout, this, &PlayoutEngine::prerollPoll);
	connect(m_rd, &Rundown::changed, this, [this]() {
		if (m_on)
			tick();
	});
}

PlayoutEngine::~PlayoutEngine() = default;

void PlayoutEngine::shutdown()
{
	// Hide our three layers (OBS may already have saved the collection by now; start() hides them again).
	cancelPreroll();
	m_housekeeping.stop();
	m_precise.stop();
	m_prerollTimer.stop();
	if (!m_down)
		for (int i = 0; i < 3; ++i)
			hideLayer(Layer(i));
	m_down = true;
	m_on = false;
}

// A scene collection is being swapped out: its sources are about to disappear, so stop touching
// them. restart() (SCENE_COLLECTION_CHANGED) builds the scene again in the new collection.
void PlayoutEngine::suspend()
{
	m_suspended = true;
	m_housekeeping.stop();
	m_precise.stop();
	m_prerollTimer.stop();
	m_armedFor = -1;
	m_preroll = Preroll();
	m_seek.active = false;
	m_onLayer = LayerNone;
	m_programIsElsewhere = false;
	++m_epoch;
}

// With automation off our three players must not show or play: a collection saved with a layer
// visible would otherwise keep playing it on the next OBS start. Program scene is not touched.
void PlayoutEngine::quiesce()
{
	if (m_on || m_down)
		return;
	for (int i = 0; i < 3; ++i)
		if (hideLayer(Layer(i)))
			m_hadScene = true;
}

// ---------------------------------------------------------------------------------------------
// Scene and layers

bool PlayoutEngine::ensureScene()
{
	OBSSourceAutoRelease sceneSrc = obs_get_source_by_name(kScene);
	if (!sceneSrc) {
		// The frontend keeps the scene once it has seen it created; release our own reference.
		obs_scene_t *created = obs_scene_create(kScene);
		if (!created)
			return false;
		sceneSrc = obs_get_source_by_name(kScene);
		obs_scene_release(created);
	}
	obs_scene_t *scene = obs_scene_from_source(sceneSrc);
	if (!scene)
		return false;

	obs_video_info ovi{};
	obs_get_video_info(&ovi);
	vec2 pos{float(ovi.base_width) / 2.f, float(ovi.base_height) / 2.f};
	vec2 bounds{float(ovi.base_width), float(ovi.base_height)};

	for (int i = 0; i < 3; ++i) {
		obs_sceneitem_t *item = obs_scene_find_source(scene, kLayerNames[i]);
		if (!item) {
			OBSSourceAutoRelease src = obs_get_source_by_name(kLayerNames[i]);
			if (!src) {
				OBSDataAutoRelease d = obs_data_create();
				obs_data_set_bool(d, "is_local_file", true);
				obs_data_set_bool(d, "looping", i == LayerFiller);
				obs_data_set_bool(d, "restart_on_activate", true);
				obs_data_set_bool(d, "close_when_inactive", false);
				obs_data_set_bool(d, "hw_decode", true);
				obs_data_set_bool(d, "clear_on_media_end", false);
				obs_data_set_int(d, "speed_percent", 100);
				src = obs_source_create("ffmpeg_source", kLayerNames[i], d, nullptr);
			}
			if (!src)
				return false;
			item = obs_scene_add(scene, src);
			if (!item)
				return false;
			obs_sceneitem_set_visible(item, false);
		}
		obs_sceneitem_set_pos(item, &pos);
		obs_sceneitem_set_alignment(item, OBS_ALIGN_CENTER);
		obs_sceneitem_set_bounds_type(item, OBS_BOUNDS_SCALE_INNER);
		obs_sceneitem_set_bounds_alignment(item, OBS_ALIGN_CENTER);
		obs_sceneitem_set_bounds(item, &bounds);
		// Re-assert the player settings (a scene collection may have changed them).
		OBSSourceAutoRelease src = obs_get_source_by_name(kLayerNames[i]);
		if (src) {
			OBSDataAutoRelease d = obs_data_create();
			obs_data_set_bool(d, "is_local_file", true);
			obs_data_set_bool(d, "looping", i == LayerFiller);
			obs_data_set_bool(d, "restart_on_activate", true);
			obs_data_set_bool(d, "close_when_inactive", false);
			obs_data_set_bool(d, "hw_decode", true);
			obs_data_set_bool(d, "clear_on_media_end", false);
			obs_data_set_int(d, "speed_percent", 100);
			obs_source_update(src, d);
		}
	}
	return true;
}

// Run f(item, source) on one of our layers, looked up by name each time.
template<typename F> static bool withLayer(int layer, F f)
{
	OBSSourceAutoRelease sceneSrc = obs_get_source_by_name(kScene);
	if (!sceneSrc)
		return false;
	obs_scene_t *scene = obs_scene_from_source(sceneSrc);
	if (!scene)
		return false;
	obs_sceneitem_t *item = obs_scene_find_source(scene, kLayerNames[layer]);
	if (!item)
		return false;
	obs_source_t *src = obs_sceneitem_get_source(item);
	f(scene, item, src);
	return true;
}

QString PlayoutEngine::playerPath(Layer l)
{
	QString out;
	withLayer(l, [&](obs_scene_t *, obs_sceneitem_t *, obs_source_t *src) {
		OBSDataAutoRelease d = obs_source_get_settings(src);
		out = QString::fromUtf8(obs_data_get_string(d, "local_file"));
	});
	return out;
}

void PlayoutEngine::setPlayerFile(Layer l, const QString &path)
{
	withLayer(l, [&](obs_scene_t *, obs_sceneitem_t *, obs_source_t *src) {
		OBSDataAutoRelease d = obs_data_create();
		obs_data_set_string(d, "local_file", QDir::toNativeSeparators(path).toUtf8().constData());
		obs_source_update(src, d);
	});
}

// OBS's media source opens its file on a thread of its own. When that fails (the drive is not mounted yet, the file
// is still being copied or is locked) the thread ends but the source keeps the dead player: it says "playing" with no
// length, and neither a restart nor the same path opens the file again. This is that state.
bool PlayoutEngine::playerDead(Layer l)
{
	int64_t duration = 0, time = 0;
	withLayer(l, [&](obs_scene_t *, obs_sceneitem_t *, obs_source_t *src) {
		duration = obs_source_media_get_duration(src);
		time = obs_source_media_get_time(src);
	});
	return duration <= 0 && time <= 0;
}

// Clearing the path makes OBS throw the old player away; setting it again then really opens the file. Two steps a
// moment apart, because OBS applies a video source's settings on its next frame and two updates in one go would be
// seen as the same path, which does nothing.
void PlayoutEngine::reloadPlayer(Layer l, const QString &path)
{
	setPlayerFile(l, QString());
	const int epoch = m_epoch;
	QTimer::singleShot(250, this, [this, l, path, epoch]() {
		if (m_down || m_suspended || !m_on || epoch != m_epoch || !playerPath(l).isEmpty())
			return; // something else has used this player meanwhile
		setPlayerFile(l, path);
		if (l == m_onLayer)
			withLayer(l, [&](obs_scene_t *, obs_sceneitem_t *, obs_source_t *src) { obs_source_media_restart(src); });
	});
}

void PlayoutEngine::applyFiller()
{
	if (!m_on)
		return;
	if (!m_settings->fillerPath.isEmpty() && playerPath(LayerFiller) != QDir::toNativeSeparators(m_settings->fillerPath))
		setPlayerFile(LayerFiller, m_settings->fillerPath);
}

bool PlayoutEngine::hideLayer(Layer l)
{
	return withLayer(l, [&](obs_scene_t *, obs_sceneitem_t *item, obs_source_t *src) {
		obs_sceneitem_set_visible(item, false);
		obs_source_media_stop(src);
	});
}

// Make layer `in` visible above the other two of OUR layers, pause the one that was on air, and
// hide it after handoverMs. Overlays the operator added above our layers stay above.
bool PlayoutEngine::bringOnAir(Layer in, int handoverMs)
{
	const Layer out = m_onLayer;
	const bool prerolled = takePreroll(in);
	m_tookPreroll = prerolled && !m_prerollMissed;
	bool ok = withLayer(in, [&](obs_scene_t *scene, obs_sceneitem_t *item, obs_source_t *src) {
		int maxPos = 0;
		for (int i = 0; i < 3; ++i)
			if (obs_sceneitem_t *it = obs_scene_find_source(scene, kLayerNames[i]))
				maxPos = std::max(maxPos, int(obs_sceneitem_get_order_position(it)));
		obs_sceneitem_set_order_position(item, maxPos);
		const bool wasVisible = obs_sceneitem_visible(item);
		obs_sceneitem_set_visible(item, true);
		if (wasVisible && !prerolled) // still in a handover: start it again from the top
			obs_source_media_restart(src);
		++m_gen[in];
	});
	if (!ok)
		return false;
	if (out != LayerNone && out != in) {
		withLayer(out, [&](obs_scene_t *, obs_sceneitem_t *, obs_source_t *src) {
			obs_source_media_play_pause(src, true); // stop its sound at once
		});
		const int gen = m_gen[out];
		QTimer::singleShot(handoverMs, this, [this, out, gen]() {
			if (!m_down && !m_suspended && m_gen[out] == gen && m_onLayer != out)
				hideLayer(out);
		});
	}
	m_onLayer = in;
	refreshProgramCopy();
	return true;
}

// ---------------------------------------------------------------------------------------------
// Program scene

void PlayoutEngine::switchProgramScene(const QString &name)
{
	OBSSourceAutoRelease target = obs_get_source_by_name(name.toUtf8().constData());
	if (!target)
		return;
	OBSSourceAutoRelease current = obs_frontend_get_current_scene();
	if (current && target == current)
		return;
	// A program change in both modes. In Studio Mode it runs the current transition to the scene and
	// leaves the preview alone (going through the preview and Transition left our scene selected in
	// the preview, which showed the stale picture).
	obs_frontend_set_current_scene(target);
	keepPreviewOffPlayout();
	refreshProgramCopy();
}

// Studio Mode with OBS's "Duplicate Scene" (on by default): every transition puts a private copy of
// the scene on program, and a copy keeps the item visibility it had at that moment. Layers shown or
// hidden afterwards never reach the picture, so a cold start came out black and the second item of
// a run kept showing the first. After a layer change, send the scene to program again so that OBS
// takes a fresh copy (again a little later, in case a transition was still running). With the option
// off, or outside Studio Mode, this does nothing.
void PlayoutEngine::refreshProgramCopy()
{
	if (m_down || m_suspended || !obs_frontend_preview_program_mode_active())
		return;
	auto once = [this]() {
		if (m_down || m_suspended || !m_on || m_programIsElsewhere || !obs_frontend_preview_program_mode_active())
			return;
		OBSSourceAutoRelease target = obs_get_source_by_name(kScene);
		OBSSourceAutoRelease cur = obs_frontend_get_current_scene();
		if (!target || !cur || QString::fromUtf8(obs_source_get_name(cur)) != kScene)
			return;
		obs_frontend_set_current_scene(target);
		keepPreviewOffPlayout();
	};
	QTimer::singleShot(0, this, once);
	QTimer::singleShot(650, this, once);
}

// In Studio Mode a scene that is selected in the preview while it is also on program (or while a
// live scene is on program) is shown from a private copy whose layers are not the ones this plugin
// drives, so Transition showed a stale or black picture. While automation is on, move the preview
// to another scene whenever the playout scene lands there. Nothing is done in normal mode.
void PlayoutEngine::keepPreviewOffPlayout()
{
	if (!m_on || m_suspended || m_down || !obs_frontend_preview_program_mode_active())
		return;
	OBSSourceAutoRelease prev = obs_frontend_get_current_preview_scene();
	if (!prev || QString::fromUtf8(obs_source_get_name(prev)) != kScene)
		return;
	// Park the preview on the scene of the next live item (within a day) if it exists, else the first other scene.
	QString park;
	const qint64 now = QDateTime::currentMSecsSinceEpoch();
	for (const Item &it : m_rd->itemsInRange(now, now + qint64(24) * 3600 * 1000)) {
		if (it.kind != Item::Live)
			continue;
		OBSSourceAutoRelease live = obs_get_source_by_name(it.scene.toUtf8().constData());
		if (live) {
			park = it.scene;
			break;
		}
	}
	if (park.isEmpty()) {
		obs_frontend_source_list list = {};
		obs_frontend_get_scenes(&list);
		for (size_t i = 0; i < list.sources.num && park.isEmpty(); ++i) {
			const QString n = QString::fromUtf8(obs_source_get_name(list.sources.array[i]));
			if (n != kScene)
				park = n;
		}
		obs_frontend_source_list_free(&list);
	}
	if (park.isEmpty())
		return;
	OBSSourceAutoRelease target = obs_get_source_by_name(park.toUtf8().constData());
	if (!target)
		return;
	obs_frontend_set_current_preview_scene(target);
	QByteArray h;
	blog(LOG_INFO, "[evotv-playout] studio mode: moved the preview off the playout scene to \"%s\"", u8(park, h));
}

void PlayoutEngine::returnToPlayoutScene()
{
	OBSSourceAutoRelease current = obs_frontend_get_current_scene();
	const QString cur = current ? QString::fromUtf8(obs_source_get_name(current)) : QString();
	if (cur != kScene) {
		switchProgramScene(kScene);
		blog(LOG_INFO, "[evotv-playout] live return scene=\"%s\"", kScene);
	}
	m_programIsElsewhere = false;
}

// ---------------------------------------------------------------------------------------------
// Takes

void PlayoutEngine::reportFiller(qint64 now)
{
	QString sub;
	if (auto n = m_rd->nextAfter(now))
		sub = "Next: " + n->title + " at " + m_rd->timeOf(n->startMs).toString("HH:mm");
	m_now->report(m_settings->fillerTitle.isEmpty() ? "EVO TV" : m_settings->fillerTitle, sub, now, 0);
}

void PlayoutEngine::takeFiller(qint64 now, const QString &reason)
{
	if (m_programIsElsewhere)
		returnToPlayoutScene();
	const qint64 sched = m_rd->lastBoundaryAtOrBefore(now);
	const QString rs = reason;
	if (m_settings->fillerPath.isEmpty() || !QFileInfo::exists(m_settings->fillerPath))
		blog(LOG_WARNING, "[evotv-playout] filler file is not set or missing; the gap will be empty");
	bringOnAir(LayerFiller, 400);
	m_mode = Mode::Filler;
	m_itemId.clear();
	m_takeAt = now;
	m_kicks = 0;
	m_opened = false;
	m_stalled = false;
	m_lastReload = now;
	m_reloads = 0;
	const qint64 sc = (reason == "boundary" && sched >= 0) ? sched : now;
	blog(LOG_INFO, "[evotv-playout] take filler reason=%s scheduled=%lld actual=%lld late=%lldms",
	     rs.toUtf8().constData(), ll(sc), ll(now), ll(now - sc));
	reportFiller(now);
}

void PlayoutEngine::takeFile(const Item &item, qint64 now, const QString &reason)
{
	if (!QFileInfo::exists(item.path)) {
		blog(LOG_WARNING, "[evotv-playout] file missing for item=%s file=\"%s\" (name only, no folder), using filler",
		     item.id.toUtf8().constData(), QFileInfo(item.path).fileName().toUtf8().constData());
		takeFiller(now, "missing");
		m_itemId = item.id;
		m_lastLook = now;
		m_looks = 0;
		return;
	}
	if (m_programIsElsewhere)
		returnToPlayoutScene();
	const Layer in = (m_lastPlayer == LayerA) ? LayerB : LayerA;
	const QString nativePath = QDir::toNativeSeparators(item.path);
	if (playerPath(in) != nativePath)
		setPlayerFile(in, item.path);
	else if (playerDead(in))
		reloadPlayer(in, item.path); // the same path as last time, and it never opened
	m_stalled = false;
	bringOnAir(in, 400);
	m_lastPlayer = in;
	m_mode = Mode::File;
	m_itemId = item.id;
	m_takeAt = now;
	m_kicks = 0;
	m_opened = false;
	m_lastReload = now;
	m_reloads = 0;
	m_lenChecked = false;
	const qint64 offset = std::max<qint64>(0, now - item.startMs);
	const qint64 sched = (reason == "boundary") ? m_rd->lastBoundaryAtOrBefore(now) : now;
	const qint64 sc = sched >= 0 ? sched : now;
	QByteArray h;
	blog(LOG_INFO,
	     "[evotv-playout] take item=%s kind=file reason=%s scheduled=%lld actual=%lld late=%lldms offset=%lld in=%lld out=%lld title=\"%s\"",
	     item.id.toUtf8().constData(), reason.toUtf8().constData(), ll(sc), ll(now), ll(now - sc), ll(offset),
	     ll(item.inPointMs), ll(item.outPointMs), u8(item.title, h));
	if (offset > 1000 || (item.inPointMs > 0 && !m_tookPreroll)) {
		m_seek.active = true;
		m_seek.layer = in;
		m_seek.itemId = item.id;
		m_seek.polls = 0;
	} else {
		m_seek.active = false;
	}
	m_repSig = item.title + "|" + item.subtitle + "|" + QString::number(item.durationMs);
	m_now->report(item.title, item.subtitle, item.startMs, item.durationMs, item.id, item.kind == Item::Live);
}

void PlayoutEngine::takeLive(const Item &item, qint64 now, const QString &reason)
{
	OBSSourceAutoRelease target = obs_get_source_by_name(item.scene.toUtf8().constData());
	if (!target) {
		blog(LOG_WARNING, "[evotv-playout] live scene \"%s\" not found, using filler",
		     item.scene.toUtf8().constData());
		takeFiller(now, "missing");
		m_itemId = item.id;
		return;
	}
	// Quiet the file player that was on air; it is hidden after the scene change has settled.
	const Layer out = m_onLayer;
	if (out != LayerNone) {
		withLayer(out, [&](obs_scene_t *, obs_sceneitem_t *, obs_source_t *src) {
			obs_source_media_play_pause(src, true);
		});
		const int gen = m_gen[out];
		QTimer::singleShot(1500, this, [this, out, gen]() {
			if (!m_down && !m_suspended && m_gen[out] == gen && m_onLayer != out)
				hideLayer(out);
		});
	}
	m_onLayer = LayerNone;
	m_mode = Mode::Live;
	m_itemId = item.id;
	m_takeAt = now;
	m_kicks = 0;
	m_opened = false;
	m_stalled = false;
	m_seek.active = false;
	m_programIsElsewhere = true;
	switchProgramScene(item.scene);
	const qint64 sched = (reason == "boundary") ? m_rd->lastBoundaryAtOrBefore(now) : now;
	const qint64 sc = sched >= 0 ? sched : now;
	QByteArray h, h2;
	blog(LOG_INFO, "[evotv-playout] live switch scene=\"%s\" item=%s", u8(item.scene, h),
	     item.id.toUtf8().constData());
	blog(LOG_INFO,
	     "[evotv-playout] take item=%s kind=live reason=%s scheduled=%lld actual=%lld late=%lldms offset=%lld title=\"%s\"",
	     item.id.toUtf8().constData(), reason.toUtf8().constData(), ll(sc), ll(now), ll(now - sc),
	     ll(std::max<qint64>(0, now - item.startMs)), u8(item.title, h2));
	m_repSig = item.title + "|" + item.subtitle + "|" + QString::number(item.durationMs);
	m_now->report(item.title, item.subtitle, item.startMs, item.durationMs, item.id, item.kind == Item::Live);
}

void PlayoutEngine::takeFor(const std::optional<Item> &cur, qint64 now)
{
	QString reason;
	const qint64 lb = m_rd->lastBoundaryAtOrBefore(now);
	if (m_startup)
		reason = "start";
	else if (lb >= 0 && now - lb <= 2000)
		reason = "boundary";
	else
		reason = "edit";
	if (!cur) {
		takeFiller(now, reason);
	} else if (cur->kind == Item::Live) {
		takeLive(*cur, now, reason);
	} else {
		takeFile(*cur, now, reason);
	}
	emit stateChanged();
}

// ---------------------------------------------------------------------------------------------
// Clock

void PlayoutEngine::tick()
{
	if (!m_on || m_suspended)
		return;
	const qint64 now = QDateTime::currentMSecsSinceEpoch();
	const auto cur = m_rd->onAirAt(now);
	const QString key = cur ? cur->key() : QString("gap");
	if (m_startup || key != m_key) {
		m_key = key;
		takeFor(cur, now);
		m_startup = false;
	} else if (cur && cur->kind == Item::File && m_mode == Mode::Filler && m_itemId == cur->id) {
		takeWhenReady(*cur, now);
	} else if (cur && (m_mode == Mode::File || m_mode == Mode::Live) && m_itemId == cur->id &&
		   m_repSig != cur->title + "|" + cur->subtitle + "|" + QString::number(cur->durationMs)) {
		// The operator edited the title or length of what is on air: tell EVO TV.
		m_repSig = cur->title + "|" + cur->subtitle + "|" + QString::number(cur->durationMs);
		m_now->report(cur->title, cur->subtitle, cur->startMs, cur->durationMs, cur->id, cur->kind == Item::Live);
	} else if (m_mode == Mode::File && !m_seek.active && !m_stalled && now - m_takeAt > 1000 && m_onLayer != LayerNone &&
		   (m_opened || !playerDead(m_onLayer))) {
		// A file that ends before its slot: filler until the next boundary.
		obs_media_state st = OBS_MEDIA_STATE_NONE;
		withLayer(m_onLayer, [&](obs_scene_t *, obs_sceneitem_t *, obs_source_t *src) {
			st = obs_source_media_get_state(src);
		});
		if (st == OBS_MEDIA_STATE_ENDED) {
			qint64 mt = -1, md = -1;
			withLayer(m_onLayer, [&](obs_scene_t *, obs_sceneitem_t *, obs_source_t *src) {
				mt = obs_source_media_get_time(src);
				md = obs_source_media_get_duration(src);
			});
			blog(LOG_INFO, "[evotv-playout] media ended item=%s time=%lld duration=%lld since-take=%lld",
			     m_itemId.toUtf8().constData(), ll(mt), ll(md), ll(now - m_takeAt));
			// A finished file reports its time as 0, so judge by the schedule instead: if we are
			// well short of the file's length, it was stopped early, not finished.
			const auto cur = m_rd->find(m_itemId);
			const qint64 expected = cur ? cur->filePositionAt(now) : 0;
			if (md > 0 && expected < md - 2500) {
				// Stopped early (the scene was switched away and back, or the player was
				// restarted by hand): take the item again at the right point.
				blog(LOG_INFO, "[evotv-playout] media stopped early, taking item=%s again",
				     m_itemId.toUtf8().constData());
				m_key.clear();
			} else {
				takeFiller(now, "ended");
				emit stateChanged();
			}
		}
	}
	keepPreviewOffPlayout(); // Studio Mode only: cheap when it is off
	ensurePlaying(now);
	reloadIfDead(now);
	checkFileLength(now);
	checkSeek(now);
	preload(now);
	prerollTick(now);
	armTimer(now);
}

// A player that was made visible must be playing. "Restart on activate" does not fire when the
// scene was already active (Studio Mode, or a collection saved with the player visible), which left
// the program black and the seek waiting forever. If the on-air player is stopped a moment after
// the take, start it ourselves (at most 3 kicks per take).
void PlayoutEngine::ensurePlaying(qint64 now)
{
	if ((m_mode != Mode::File && m_mode != Mode::Filler) || m_onLayer == LayerNone)
		return;
	if (now - m_takeAt < 600 || m_kicks >= 3 || now - m_lastKick < 800)
		return;
	if (m_mode == Mode::File && m_itemId.isEmpty())
		return;
	obs_media_state st = OBS_MEDIA_STATE_NONE;
	withLayer(m_onLayer, [&](obs_scene_t *, obs_sceneitem_t *, obs_source_t *src) {
		st = obs_source_media_get_state(src);
	});
	if (st != OBS_MEDIA_STATE_STOPPED && st != OBS_MEDIA_STATE_NONE)
		return;
	// A file that really finished is handled by the media-ended path, not here.
	if (m_mode == Mode::File) {
		const auto it = m_rd->find(m_itemId);
		if (!it || now >= it->airEndMs())
			return;
	}
	++m_kicks;
	m_lastKick = now;
	blog(LOG_INFO, "[evotv-playout] player layer=%d was stopped %lldms after the take, starting it (kick %d)",
	     int(m_onLayer), ll(now - m_takeAt), m_kicks);
	withLayer(m_onLayer, [&](obs_scene_t *, obs_sceneitem_t *, obs_source_t *src) { obs_source_media_restart(src); });
	if (m_mode == Mode::File && m_seek.layer == m_onLayer) {
		m_seek.active = true; // seek again once it plays
		m_seek.polls = 0;
	}
}

// Two seconds after a take the player on air has a length. If it has none it has not opened its file: open it again
// 5 seconds after the take, then 10, 20 and every 30 seconds after that, for as long as it is due. The waits grow
// because a slow disk or share may still be opening it, and throwing that player away starts it from nothing.
void PlayoutEngine::reloadIfDead(qint64 now)
{
	if ((m_mode != Mode::File && m_mode != Mode::Filler) || m_onLayer == LayerNone || now - m_takeAt < 2000)
		return;
	if (!playerDead(m_onLayer)) {
		m_opened = true;
		if (m_stalled) {
			m_stalled = false;
			emit stateChanged();
		}
		return;
	}
	// A file that opened and has finished can read as empty too: that is the "media ended" case, not a failed open.
	if (m_opened || now - m_lastReload < Rundown::retryGapMs(m_reloads, 5000, 30000))
		return;
	QString path = m_settings->fillerPath;
	if (m_mode == Mode::File) {
		const auto it = m_rd->find(m_itemId);
		if (!it)
			return;
		path = it->path;
	}
	m_lastReload = now; // before touching the disk: on a share that is gone, exists() itself takes seconds
	if (path.isEmpty() || !QFileInfo::exists(path))
		return;
	++m_reloads;
	if (!m_stalled) {
		m_stalled = true;
		emit stateChanged();
	}
	blog(LOG_WARNING, "[evotv-playout] file=\"%s\" did not open, opening it again (name only, no folder)",
	     QFileInfo(path).fileName().toUtf8().constData());
	reloadPlayer(m_onLayer, path);
	if (m_mode == Mode::File) {
		m_seek.active = true; // go to the point the clock says once it plays
		m_seek.layer = m_onLayer;
		m_seek.itemId = m_itemId;
		m_seek.polls = 0;
	}
}

// The file was not there when its time came (a drive still mounting at start). When it appears it is opened on the
// player that is not on screen, and the filler stays on air until it really opens: one that is still being copied is
// there but cannot be read, and taking it at once put black on air in place of the filler.
void PlayoutEngine::takeWhenReady(const Item &item, qint64 now)
{
	const auto next = m_rd->nextAfter(now);
	if (next && next->startMs - now <= 8000)
		return; // the idle player is needed for what comes next
	const Layer idle = (m_lastPlayer == LayerA) ? LayerB : LayerA;
	const QString nativePath = QDir::toNativeSeparators(item.path);
	const bool ready = playerPath(idle) == nativePath && !playerDead(idle);
	if (now - m_lastLook < (ready ? 1000 : Rundown::retryGapMs(m_looks, 5000, 30000)))
		return;
	m_lastLook = now; // before touching the disk: on a share that is gone, exists() itself takes seconds
	if (!QFileInfo::exists(item.path))
		return;
	if (ready) {
		blog(LOG_INFO, "[evotv-playout] the file of item=%s is there now, taking it", item.id.toUtf8().constData());
		m_key.clear();
		return;
	}
	++m_looks;
	if (playerPath(idle) != nativePath)
		setPlayerFile(idle, item.path);
	else
		reloadPlayer(idle, item.path);
}

// Once per take, compare what OBS reads from the file on air with the length stored when it was added.
// A file replaced on disk keeps its old stored length, which would move the end of the item. The stored
// length is corrected (through the rundown, on the next turn of the event loop) and the log says so.
void PlayoutEngine::checkFileLength(qint64 now)
{
	if (m_lenChecked || m_mode != Mode::File || m_onLayer == LayerNone || m_itemId.isEmpty() || now - m_takeAt < 1500)
		return;
	qint64 md = -1;
	obs_media_state st = OBS_MEDIA_STATE_NONE;
	withLayer(m_onLayer, [&](obs_scene_t *, obs_sceneitem_t *, obs_source_t *src) {
		st = obs_source_media_get_state(src);
		md = obs_source_media_get_duration(src);
	});
	if (st != OBS_MEDIA_STATE_PLAYING || md <= 0)
		return;
	m_lenChecked = true;
	const auto it = m_rd->find(m_itemId);
	if (!it || it->kind != Item::File || std::llabs(md - it->fileLengthMs) <= 1500)
		return;
	if (it->fileLengthMs <= 0)
		blog(LOG_INFO, "[evotv-playout] file length learned item=%s length=%lld", m_itemId.toUtf8().constData(), ll(md));
	else
		blog(LOG_WARNING, "[evotv-playout] file length differs item=%s stored=%lld now=%lld, using the file's length",
		     m_itemId.toUtf8().constData(), ll(it->fileLengthMs), ll(md));
	const QString id = m_itemId;
	QTimer::singleShot(0, this, [this, id, md]() {
		m_rd->learnFileLength(id, md); // a measurement: does not count as an edit
	});
}

void PlayoutEngine::checkSeek(qint64 now)
{
	if (!m_seek.active)
		return;
	auto item = m_rd->find(m_seek.itemId);
	if (!item || m_seek.layer == LayerNone || m_itemId != m_seek.itemId) {
		m_seek.active = false;
		return;
	}
	obs_media_state st = OBS_MEDIA_STATE_NONE;
	withLayer(m_seek.layer, [&](obs_scene_t *, obs_sceneitem_t *, obs_source_t *src) {
		st = obs_source_media_get_state(src);
	});
	if (st == OBS_MEDIA_STATE_PLAYING && !playerDead(m_seek.layer)) { // a seek before the file is open is lost
		m_seek.active = false;
		seekTo(item->id, m_seek.layer, 0, 300);
	} else if (++m_seek.polls > 60) {
		blog(LOG_WARNING, "[evotv-playout] could not seek item=%s (player state %d)",
		     m_seek.itemId.toUtf8().constData(), int(st));
		m_seek.active = false;
	}
}

void PlayoutEngine::cancelPreroll()
{
	if (m_preroll.layer == LayerNone)
		return;
	const Layer l = m_preroll.layer;
	m_preroll = Preroll();
	m_prerollTimer.stop();
	withLayer(l, [&](obs_scene_t *, obs_sceneitem_t *item, obs_source_t *src) {
		obs_source_dec_active(src);
		obs_source_set_muted(src, false);
		obs_sceneitem_set_visible(item, false);
		obs_source_media_stop(src);
	});
}

bool PlayoutEngine::takePreroll(Layer in)
{
	if (m_preroll.layer != in)
		return false;
	const bool paused = m_preroll.paused;
	m_prerollMissed = m_preroll.missed || (m_preroll.inMs > 0 && !m_preroll.paused);
	m_preroll = Preroll();
	m_prerollTimer.stop();
	withLayer(in, [&](obs_scene_t *, obs_sceneitem_t *, obs_source_t *src) {
		obs_source_set_muted(src, false);
		if (paused)
			obs_source_media_play_pause(src, false);
	});
	// Our extra "active" hold is released once the scene switch has made it truly active.
	const int epoch = m_epoch;
	QTimer::singleShot(1500, this, [this, in, epoch]() {
		if (m_down || m_suspended || epoch != m_epoch) // the sources it counted were swapped out meanwhile
			return;
		withLayer(in, [&](obs_scene_t *, obs_sceneitem_t *, obs_source_t *src) { obs_source_dec_active(src); });
	});
	return true;
}

// Preroll state machine (30 ms timer). The layer is started muted, then held on its first frame;
// for an item with an in point it is then moved to the in point while paused, so the take shows the
// in point from its very first frame.
void PlayoutEngine::prerollPoll()
{
	if (m_preroll.layer == LayerNone || m_preroll.paused)
		return;
	const qint64 now = QDateTime::currentMSecsSinceEpoch();
	withLayer(m_preroll.layer, [&](obs_scene_t *, obs_sceneitem_t *, obs_source_t *src) {
		const obs_media_state st = obs_source_media_get_state(src);
		const qint64 t = obs_source_media_get_time(src);
		if (m_preroll.phase == 0) {
			if (st == OBS_MEDIA_STATE_PLAYING && t > 0) {
				if (m_preroll.inMs > 0) {
					// A seek only takes effect while the file plays (a paused seek is ignored), so
					// seek now and hold the picture the moment it reaches the in point.
					obs_source_media_set_time(src, m_preroll.inMs);
					m_preroll.phase = 1;
					m_preroll.t0 = now;
					m_preroll.lastSeek = now;
				} else {
					obs_source_media_play_pause(src, true); // hold on the first frame
					m_preroll.paused = true;
				}
			}
		} else if (m_preroll.phase == 1) {
			if (st == OBS_MEDIA_STATE_PLAYING && t >= m_preroll.inMs && t < m_preroll.inMs + 3000) {
				obs_source_media_play_pause(src, true);
				m_preroll.paused = true;
				blog(LOG_INFO, "[evotv-playout] preroll at in point time=%lld in=%lld", ll(t), ll(m_preroll.inMs));
			} else if (t < m_preroll.inMs && now - m_preroll.lastSeek > 400) {
				// The first seek can be lost while the file is still opening: ask again.
				obs_source_media_set_time(src, m_preroll.inMs);
				m_preroll.lastSeek = now;
			} else if (now - m_preroll.t0 > 3000) {
				obs_source_media_play_pause(src, true);
				m_preroll.paused = true;
				m_preroll.missed = true; // the take seeks again
				blog(LOG_WARNING, "[evotv-playout] preroll could not reach the in point time=%lld in=%lld",
				     ll(t), ll(m_preroll.inMs));
			}
		}
	});
	if (m_preroll.paused)
		m_prerollTimer.stop();
}

// Start the next file (or the filler) a moment early, muted and held on its first frame, so the take
// has a picture on its very first frame: while a live scene is on air (900 ms ahead), and for a file
// with an in point (3.5 s ahead, the seek to the in point needs time).
void PlayoutEngine::prerollTick(qint64 now)
{
	const bool live = (m_mode == Mode::Live && m_programIsElsewhere);
	const qint64 nb = m_rd->nextBoundaryAfter(now);
	const auto up = nb >= 0 ? m_rd->onAirAt(nb) : std::optional<Item>();
	const bool upIn = up && up->kind == Item::File && up->inPointMs > 0;
	if (!live) {
		const bool wanted = upIn && nb - now <= 3500 && QFileInfo::exists(up->path) &&
				    !(m_mode == Mode::File && m_itemId == up->id);
		if (!wanted) {
			cancelPreroll();
			return;
		}
	} else if (nb < 0 || nb - now > (upIn ? 3500 : 900)) {
		return;
	}
	Layer target = LayerFiller;
	if (up) {
		if (up->kind != Item::File || !QFileInfo::exists(up->path)) {
			cancelPreroll();
			return;
		}
		target = (m_lastPlayer == LayerA) ? LayerB : LayerA;
		if (playerPath(target) != QDir::toNativeSeparators(up->path))
			setPlayerFile(target, up->path);
	} else if (m_settings->fillerPath.isEmpty() || !QFileInfo::exists(m_settings->fillerPath)) {
		return;
	}
	const qint64 inMs = upIn ? up->inPointMs : 0;
	if (m_preroll.layer == target && m_preroll.inMs == inMs)
		return;
	cancelPreroll();
	bool ok = withLayer(target, [&](obs_scene_t *scene, obs_sceneitem_t *item, obs_source_t *src) {
		obs_source_set_muted(src, true);
		if (live) {
			// The playout scene is not on program, so the layer may be shown on top.
			int maxPos = 0;
			for (int i = 0; i < 3; ++i)
				if (obs_sceneitem_t *it = obs_scene_find_source(scene, kLayerNames[i]))
					maxPos = std::max(maxPos, int(obs_sceneitem_get_order_position(it)));
			obs_sceneitem_set_order_position(item, maxPos);
			obs_sceneitem_set_visible(item, true);
		}
		obs_source_inc_active(src); // keeps it decoding while it is not visible
		obs_source_media_restart(src);
	});
	if (ok) {
		m_preroll = Preroll();
		m_preroll.layer = target;
		m_preroll.inMs = inMs;
		m_prerollTimer.start();
		blog(LOG_INFO, "[evotv-playout] preroll layer=%d in=%lld", int(target), ll(inMs));
	}
}

// Move a file that is already playing to where the schedule says it should be. A seek takes a
// moment to land, so aim a little ahead, measure, and correct up to three times.
void PlayoutEngine::seekTo(const QString &id, Layer layer, int attempt, qint64 leadMs)
{
	auto it = m_rd->find(id);
	if (!it || m_itemId != id || layer != m_onLayer)
		return;
	const qint64 t = QDateTime::currentMSecsSinceEpoch();
	withLayer(layer, [&](obs_scene_t *, obs_sceneitem_t *, obs_source_t *src) {
		obs_source_media_set_time(src, std::max<qint64>(0, it->filePositionAt(t) + leadMs));
	});
	QTimer::singleShot(2500, this, [this, id, layer, attempt, leadMs]() {
		auto item = m_rd->find(id);
		if (!item || m_itemId != id || layer != m_onLayer)
			return;
		const qint64 t2 = QDateTime::currentMSecsSinceEpoch();
		qint64 actual = -1;
		withLayer(layer, [&](obs_scene_t *, obs_sceneitem_t *, obs_source_t *src) {
			actual = obs_source_media_get_time(src);
		});
		const qint64 target = item->filePositionAt(t2);
		const qint64 diff = actual - target;
		if (std::llabs(diff) > 400 && attempt < 2) {
			blog(LOG_INFO, "[evotv-playout] resume-try item=%s attempt=%d diff=%lld lead=%lld",
			     id.toUtf8().constData(), attempt + 1, ll(diff), ll(leadMs));
			// A seek in the middle of playing lands about 0.9 s late; later corrections learn from the error.
			seekTo(id, layer, attempt + 1, attempt == 0 ? 900 : leadMs - diff);
			return;
		}
		blog(LOG_INFO, "[evotv-playout] resume item=%s target=%lld actual=%lld diff=%lld",
		     id.toUtf8().constData(), ll(target), ll(actual), ll(diff));
	});
}

// Open the next file on the idle player a few seconds early so the cut has no black.
void PlayoutEngine::preload(qint64 now)
{
	const auto n = m_rd->nextAfter(now);
	if (!n || n->kind != Item::File || n->startMs - now > 8000)
		return;
	const Layer idle = (m_lastPlayer == LayerA) ? LayerB : LayerA;
	const QString nativePath = QDir::toNativeSeparators(n->path);
	if (playerPath(idle) == nativePath)
		return;
	bool visible = false;
	withLayer(idle, [&](obs_scene_t *, obs_sceneitem_t *item, obs_source_t *) {
		visible = obs_sceneitem_visible(item);
	});
	if (visible || !QFileInfo::exists(n->path))
		return;
	setPlayerFile(idle, n->path);
}

void PlayoutEngine::armTimer(qint64 now)
{
	const qint64 nb = m_rd->nextBoundaryAfter(now);
	if (nb < 0) {
		m_precise.stop();
		m_armedFor = -1;
		return;
	}
	if (!m_precise.isActive() || m_armedFor != nb) {
		m_armedFor = nb;
		m_precise.start(int(std::max<qint64>(1, nb - now)));
	}
}

// ---------------------------------------------------------------------------------------------
// On and off

void PlayoutEngine::setAutomation(bool on)
{
	if (on == m_on)
		return;
	if (on)
		start();
	else
		stop();
	emit automationChanged(m_on);
	emit stateChanged();
}

void PlayoutEngine::start()
{
	if (!ensureScene()) {
		blog(LOG_ERROR, "[evotv-playout] could not create the playout scene");
		return;
	}
	m_suspended = false;
	m_hadScene = true;
	for (int i = 0; i < 3; ++i)
		hideLayer(Layer(i));
	m_onLayer = LayerNone;
	m_seek.active = false;
	if (!m_settings->fillerPath.isEmpty())
		setPlayerFile(LayerFiller, m_settings->fillerPath);
	m_on = true;
	m_startup = true;
	m_key.clear();
	// Program shows the playout scene unless a live block is due.
	const auto cur = m_rd->onAirAt(QDateTime::currentMSecsSinceEpoch());
	if (!cur || cur->kind != Item::Live)
		switchProgramScene(kScene);
	blog(LOG_INFO, "[evotv-playout] automation on");
	m_housekeeping.start();
	tick();
}

void PlayoutEngine::stop()
{
	cancelPreroll();
	++m_epoch;
	m_on = false;
	m_housekeeping.stop();
	m_precise.stop();
	m_armedFor = -1;
	m_seek.active = false;
	for (int i = 0; i < 3; ++i)
		hideLayer(Layer(i));
	m_onLayer = LayerNone;
	m_stalled = false;
	m_mode = Mode::Off;
	m_itemId.clear();
	m_key.clear();
	blog(LOG_INFO, "[evotv-playout] automation off");
}

void PlayoutEngine::restart()
{
	m_suspended = false;
	if (!m_on) {
		quiesce();
		return;
	}
	stop();
	m_on = false;
	start();
	emit stateChanged();
}

void PlayoutEngine::onStreamingStarted()
{
	m_now->resend();
}
