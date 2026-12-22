#pragma once
// The OBS side: owns the "EVO TV Playout" scene (filler + two players), the clock, and the takes.
#include <QObject>
#include <QString>
#include <QTimer>
#include <optional>

#include "rundown.hpp"

struct Settings;
class NowAiring;

class PlayoutEngine : public QObject {
	Q_OBJECT
public:
	enum class Mode { Off, File, Filler, Live };
	enum Layer { LayerFiller = 0, LayerA = 1, LayerB = 2, LayerNone = -1 };

	PlayoutEngine(Rundown *rundown, Settings *settings, NowAiring *nowAiring, QObject *parent = nullptr);
	~PlayoutEngine() override;

	bool automationOn() const { return m_on; }
	void setAutomation(bool on);
	Mode mode() const { return m_mode; }
	QString currentItemId() const { return m_itemId; }
	// The player on air has not opened its file (still being copied, drive not ready, broken): it is tried again.
	bool stalled() const { return m_stalled; }
	// Call after the filler settings change.
	void applyFiller();
	void onStreamingStarted();
	void restart(); // scene collection changed: build the scene again
	void shutdown(); // module unload: stop timers, leave OBS clean
	void suspend();  // scene collection is changing: stop touching OBS sources
	void quiesce();  // automation off: make sure our players are hidden and stopped
	// Studio Mode: while automation is on, the playout scene is never left selected in the preview.
	void keepPreviewOffPlayout();

	static const char *sceneName();

signals:
	void stateChanged();
	void automationChanged(bool on);

private slots:
	void tick();

private:
	struct Ctx;
	void start();
	void stop();
	void takeFor(const std::optional<Item> &cur, qint64 now);
	void takeFile(const Item &item, qint64 now, const QString &reason);
	void takeFiller(qint64 now, const QString &reason);
	void takeLive(const Item &item, qint64 now, const QString &reason);
	bool bringOnAir(Layer in, int handoverMs);
	bool hideLayer(Layer l);
	void preload(qint64 now);
	void armTimer(qint64 now);
	void returnToPlayoutScene();
	void refreshProgramCopy();
	void switchProgramScene(const QString &name);
	void reportFiller(qint64 now);
	bool ensureScene();
	QString playerPath(Layer l);
	void setPlayerFile(Layer l, const QString &path);
	void checkSeek(qint64 now);
	void ensurePlaying(qint64 now);
	void checkFileLength(qint64 now);
	void reloadIfDead(qint64 now);
	void takeWhenReady(const Item &item, qint64 now);
	bool playerDead(Layer l);
	void reloadPlayer(Layer l, const QString &path);
	void prerollTick(qint64 now);
	void cancelPreroll();
	bool takePreroll(Layer in); // true when `in` was pre-rolled and is now released for air
	void prerollPoll();
	void seekTo(const QString &id, Layer layer, int attempt, qint64 leadMs);

	Rundown *m_rd;
	Settings *m_settings;
	NowAiring *m_now;
	QTimer m_housekeeping;
	QTimer m_precise;
	qint64 m_armedFor = -1;

	bool m_on = false;
	bool m_startup = false;
	bool m_suspended = false;
	bool m_down = false;
	bool m_hadScene = false;
	int m_kicks = 0;
	qint64 m_lastKick = 0;
	qint64 m_lastReload = 0; // the take, or the last look at a player on air that has not opened
	int m_reloads = 0;       // times it was opened again since the take: each one waits longer
	qint64 m_lastLook = 0;   // the same pair for a file that was not there when its time came
	int m_looks = 0;
	bool m_stalled = false;
	bool m_opened = false; // the player on air has shown a length or a position since its take
	QString m_repSig; // title|subtitle|length last reported for the item on air
	Mode m_mode = Mode::Off;
	QString m_key;      // what is on air now (id|start|source) or "gap"
	QString m_itemId;
	Layer m_onLayer = LayerNone;
	Layer m_lastPlayer = LayerB; // next file goes to A
	qint64 m_takeAt = 0;
	bool m_programIsElsewhere = false; // a live scene is on program
	int m_gen[3] = {0, 0, 0};

	// Coming back from a live scene, the next player is started a moment early (muted, paused on
	// its first frame, active) so the cut back has a picture on the very first frame.
	struct Preroll {
		Layer layer = LayerNone;
		bool paused = false;
		int phase = 0;     // 0 waiting for the first frame, 1 moving to the in point
		qint64 inMs = 0;   // in point to hold at (0 = the start of the file)
		qint64 t0 = 0;
		qint64 lastSeek = 0;
		bool missed = false;
	} m_preroll;
	bool m_lenChecked = false;     // the file on air was measured once against the length stored in the rundown
	int m_epoch = 0;               // bumped when the scene collection is swapped or automation stops: old timers must not touch OBS
	bool m_tookPreroll = false;    // the layer just taken was already held at its in point
	bool m_prerollMissed = false;
	QTimer m_prerollTimer;

	// A file that must be moved to the right point once it is playing.
	struct Seek {
		bool active = false;
		Layer layer = LayerNone;
		QString itemId;
		int polls = 0;
	} m_seek;
};
