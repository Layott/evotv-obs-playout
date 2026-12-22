#include "dialogs.hpp"
#include "media-probe.hpp"

#include <QDateTime>
#include <QDialogButtonBox>
#include <QGuiApplication>
#include <QScreen>
#include <QScrollArea>
#include <algorithm>
#include <QDir>
#include <QHeaderView>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QUuid>
#include <QUrl>
#include <algorithm>
#include <cstdlib>
#include <QPushButton>
#include <QVBoxLayout>
#include <obs-frontend-api.h>
#include <obs-module.h>

#include "playout-engine.hpp"
#include "playout-http.hpp"
#include "publish-core.hpp"

static const char *kMediaFilter =
	"Video files (*.mp4 *.mov *.mkv *.m4v *.avi *.wmv *.flv *.ts *.webm *.mpg *.mpeg);;All files (*.*)";

QStringList liveSceneNames()
{
	QStringList out;
	obs_frontend_source_list list = {};
	obs_frontend_get_scenes(&list);
	for (size_t i = 0; i < list.sources.num; ++i) {
		const QString n = QString::fromUtf8(obs_source_get_name(list.sources.array[i]));
		if (n != PlayoutEngine::sceneName())
			out << n;
	}
	obs_frontend_source_list_free(&list);
	return out;
}

QString formatLength(qint64 ms)
{
	if (ms <= 0)
		return "?";
	const qint64 s = ms / 1000;
	return QString("%1:%2:%3").arg(s / 3600).arg((s / 60) % 60, 2, 10, QChar('0')).arg(s % 60, 2, 10, QChar('0'));
}

QTime msToTime(qint64 ms)
{
	const qint64 s = std::max<qint64>(0, ms) / 1000;
	return QTime(int((s / 3600) % 24), int((s / 60) % 60), int(s % 60));
}

qint64 timeToMs(const QTime &t)
{
	return qint64(t.hour()) * 3600000 + qint64(t.minute()) * 60000 + qint64(t.second()) * 1000;
}

QString airsText(const Rundown *rd, qint64 startMs, qint64 endMs, const QDate &day)
{
	auto fmt = [&](qint64 ms) {
		QString t = rd->timeOf(ms).toString("HH:mm:ss");
		if (rd->dayOf(ms) != day)
			t = rd->dayOf(ms).toString("ddd d MMM") + " " + t;
		return t;
	};
	return "Airs " + fmt(startMs) + " to " + fmt(endMs);
}

static QTimeEdit *timeEdit(const QTime &t)
{
	auto *e = new QTimeEdit(t);
	e->setDisplayFormat("HH:mm:ss");
	return e;
}

static QDateEdit *dateEdit(const QDate &d)
{
	auto *e = new QDateEdit(d);
	e->setCalendarPopup(true);
	e->setDisplayFormat("ddd d MMM yyyy");
	return e;
}

// ------------------------------------------------------------------------------------------ item

ItemDialog::ItemDialog(Rundown *rd, const Item &item, bool isNew, QWidget *parent)
	: QDialog(parent), m_rd(rd), m_item(item)
{
	setWindowTitle(isNew ? "Add item" : "Edit item");
	setMinimumWidth(460);
	auto *form = new QFormLayout;
	m_form = form;

	m_kind = new QComboBox;
	m_kind->addItem("Video file", int(Item::File));
	m_kind->addItem("Live block (OBS scene)", int(Item::Live));
	m_kind->setCurrentIndex(item.kind == Item::File ? 0 : 1);
	form->addRow("Type", m_kind);

	m_title = new QLineEdit(item.title);
	m_subtitle = new QLineEdit(item.subtitle);
	form->addRow("Title", m_title);
	form->addRow("Subtitle", m_subtitle);

	m_path = new QLineEdit(item.path);
	m_browse = new QPushButton("Browse");
	m_pathRow = new QWidget;
	auto *ph = new QHBoxLayout(m_pathRow);
	ph->setContentsMargins(0, 0, 0, 0);
	ph->addWidget(m_path, 1);
	ph->addWidget(m_browse);
	form->addRow("File", m_pathRow);

	m_scene = new QComboBox;
	m_scene->addItems(liveSceneNames());
	if (!item.scene.isEmpty() && m_scene->findText(item.scene) < 0)
		m_scene->addItem(item.scene);
	m_scene->setCurrentText(item.scene);
	form->addRow("Scene", m_scene);

	m_fileLen = new QLabel;
	m_in = timeEdit(msToTime(item.inPointMs));
	m_out = timeEdit(msToTime(item.outPointMs));
	m_in->setToolTip("Where in the file the picture starts. 00:00:00 is the start of the file.");
	m_out->setToolTip("Where in the file the picture stops. 00:00:00 means to the end of the file.");
	form->addRow("File length", m_fileLen);
	form->addRow("In point", m_in);
	form->addRow("Out point (0 = to the end)", m_out);

	m_day = dateEdit(rd->dayOf(item.startMs));
	m_start = timeEdit(rd->timeOf(item.startMs));
	m_length = timeEdit(msToTime(item.durationMs));
	form->addRow("Day", m_day);
	form->addRow("Starts at", m_start);
	form->addRow("Length", m_length);
	m_airs = new QLabel;
	QFont af = m_airs->font();
	af.setBold(true);
	m_airs->setFont(af);
	m_warn = new QLabel;
	m_warn->setStyleSheet("color: #e6a028;");
	m_warn->setWordWrap(true);
	form->addRow("", m_airs);
	form->addRow("", m_warn);
	m_hint = new QLabel;
	form->addRow("", m_hint);

	auto *bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
	connect(bb, &QDialogButtonBox::accepted, this, [this]() {
		const bool file = m_kind->currentIndex() == 0;
		if (file && m_path->text().trimmed().isEmpty()) {
			m_hint->setText("Choose a video file first.");
			return;
		}
		if (!file && m_scene->currentText().isEmpty()) {
			m_hint->setText("Choose an OBS scene first.");
			return;
		}
		if (file) {
			const qint64 in = timeToMs(m_in->time());
			const qint64 out = timeToMs(m_out->time());
			const qint64 end = out > 0 ? out : m_item.fileLengthMs;
			if (end > 0 && end <= in) {
				m_hint->setText(out > 0 ? "The out point must be after the in point." : "The in point is at or past the end of the file.");
				return;
			}
		}
		accept();
	});
	connect(bb, &QDialogButtonBox::rejected, this, &QDialog::reject);
	auto *lay = new QVBoxLayout(this);
	lay->addLayout(form);
	lay->addWidget(bb);

	connect(m_browse, &QPushButton::clicked, this, &ItemDialog::browse);
	connect(m_kind, &QComboBox::currentIndexChanged, this, &ItemDialog::kindChanged);
	connect(m_in, &QTimeEdit::timeChanged, this, &ItemDialog::inOutChanged);
	connect(m_out, &QTimeEdit::timeChanged, this, &ItemDialog::inOutChanged);
	connect(m_day, &QDateEdit::dateChanged, this, &ItemDialog::updateAirs);
	connect(m_start, &QTimeEdit::timeChanged, this, &ItemDialog::updateAirs);
	connect(m_length, &QTimeEdit::timeChanged, this, &ItemDialog::updateAirs);
	m_fileLen->setText(item.fileLengthMs > 0 ? formatLength(item.fileLengthMs) : "not read yet");
	kindChanged();
	if (m_item.kind == Item::File && !m_item.path.isEmpty() && QFileInfo::exists(m_item.path))
		probeFile(m_item.path); // also when the length is known: the file may have been replaced since
	if (m_item.durationMs <= 0 && m_kind->currentIndex() == 0)
		m_hint->setText("Length not known yet. Type it in if the file cannot be read.");
	updateAirs();
}

// Learn the full length of a file, show it, and (for a freshly chosen file) set the length to it.
void ItemDialog::probeFile(const QString &path)
{
	MediaProbe::probe(path, this, [this, path](qint64 ms) {
		if (m_path->text().trimmed() != path)
			return;
		const qint64 before = m_item.fileLengthMs;
		if (ms > 0)
			m_item.fileLengthMs = ms;
		m_fileLen->setText(ms > 0 ? formatLength(ms) : (before > 0 ? formatLength(before) + " (could not be read again)" : "could not be read"));
		if (ms > 0 && timeToMs(m_length->time()) == 0)
			m_length->setTime(msToTime(ms - timeToMs(m_in->time())));
		if (ms > 0 && before > 0 && std::llabs(ms - before) > 1000) {
			m_warn->setText("The file is " + formatLength(ms) + " long now, it was " + formatLength(before) +
					" when it was added. Check In, Out and Length, then press OK to keep the new length.");
			return; // keep this warning on screen; the operator's In, Out and Length are not touched
		}
		// An existing item keeps the slot the operator set (it may be longer than the file, the filler follows);
		// the length is only filled in when it was empty.
		updateAirs();
	});
}

// The length of the part of the file that plays follows In and Out (the operator can still make the
// slot shorter afterwards).
void ItemDialog::inOutChanged()
{
	if (m_setting)
		return;
	const qint64 in = timeToMs(m_in->time());
	qint64 out = timeToMs(m_out->time());
	const qint64 full = m_item.fileLengthMs;
	m_setting = true;
	if (full > 0 && out > full) {
		out = full;
		m_out->setTime(msToTime(out));
	}
	const qint64 end = out > 0 ? out : full;
	if (end > 0 && end <= in) {
		m_hint->setText("The out point must be after the in point.");
	} else if (end > in) {
		m_length->setTime(msToTime(end - in));
		m_hint->setText(QString());
	}
	m_setting = false;
	updateAirs();
}

void ItemDialog::updateAirs()
{
	const bool file = m_kind->currentIndex() == 0;
	const qint64 start = m_rd->toMs(m_day->date(), m_start->time());
	const qint64 len = timeToMs(m_length->time());
	qint64 play = 0;
	if (file) {
		const qint64 in = timeToMs(m_in->time());
		const qint64 out0 = timeToMs(m_out->time());
		const qint64 out = out0 > 0 ? out0 : m_item.fileLengthMs;
		play = out > in ? out - in : 0;
	}
	const qint64 eff = (play > 0 && play < len) ? play : len;
	const qint64 end = start + eff;
	m_airs->setText(len > 0 ? airsText(m_rd, start, end, m_rd->dayOf(start)) + "  (" + m_rd->zone().displayName(QDateTime::fromMSecsSinceEpoch(start), QTimeZone::ShortName) + ")"
				: "Airs: set a length first");
	QString warn;
	for (const Item &o : m_rd->all()) {
		if (o.id == m_item.id || o.durationMs <= 0)
			continue;
		if (o.startMs < end && o.airEndMs() > start) {
			warn = "Overlaps \"" + o.title + "\" (" + m_rd->timeOf(o.startMs).toString("HH:mm:ss") + " to " +
			       m_rd->timeOf(o.airEndMs()).toString("HH:mm:ss") + "). The later start wins at its start time.";
			break;
		}
	}
	m_warn->setText(warn);
}

void ItemDialog::kindChanged()
{
	const bool file = m_kind->currentIndex() == 0;
	m_pathRow->setVisible(file);
	if (auto *lbl = qobject_cast<QLabel *>(m_form->labelForField(m_pathRow)))
		lbl->setVisible(file);
	if (auto *lbl = qobject_cast<QLabel *>(m_form->labelForField(m_scene)))
		lbl->setVisible(!file);
	m_scene->setVisible(!file);
	for (QWidget *w : {static_cast<QWidget *>(m_fileLen), static_cast<QWidget *>(m_in), static_cast<QWidget *>(m_out)}) {
		w->setVisible(file);
		if (auto *lbl = qobject_cast<QLabel *>(m_form->labelForField(w)))
			lbl->setVisible(file);
	}
	updateAirs();
}

void ItemDialog::browse()
{
	const QString f = QFileDialog::getOpenFileName(this, "Choose a video file", QFileInfo(m_path->text()).absolutePath(),
						       kMediaFilter);
	if (f.isEmpty())
		return;
	m_path->setText(f);
	if (m_title->text().isEmpty())
		m_title->setText(QFileInfo(f).completeBaseName().replace('_', ' '));
	m_hint->setText("Reading the length...");
	m_setting = true;
	m_in->setTime(QTime(0, 0));
	m_out->setTime(QTime(0, 0));
	m_length->setTime(QTime(0, 0));
	m_setting = false;
	m_item.fileLengthMs = 0;
	m_fileLen->setText("reading...");
	MediaProbe::probe(f, this, [this, f](qint64 ms) {
		if (m_path->text().trimmed() != f)
			return;
		m_item.fileLengthMs = ms;
		m_fileLen->setText(ms > 0 ? formatLength(ms) : "could not be read");
		if (ms > 0) {
			m_length->setTime(msToTime(ms));
			m_hint->setText("Length read from the file.");
		} else {
			m_hint->setText("The length could not be read. Type it in.");
		}
		updateAirs();
	});
}

Item ItemDialog::result() const
{
	Item it = m_item;
	it.kind = m_kind->currentIndex() == 0 ? Item::File : Item::Live;
	it.title = m_title->text().trimmed();
	it.subtitle = m_subtitle->text().trimmed();
	it.path = it.kind == Item::File ? m_path->text().trimmed() : QString();
	it.scene = it.kind == Item::Live ? m_scene->currentText() : QString();
	it.startMs = m_rd->toMs(m_day->date(), m_start->time());
	it.durationMs = timeToMs(m_length->time());
	it.inPointMs = it.kind == Item::File ? timeToMs(m_in->time()) : 0;
	it.outPointMs = it.kind == Item::File ? timeToMs(m_out->time()) : 0;
	it.fileLengthMs = it.kind == Item::File ? m_item.fileLengthMs : 0;
	if (it.title.isEmpty())
		it.title = it.kind == Item::File ? QFileInfo(it.path).completeBaseName() : it.scene;
	return it;
}

// ------------------------------------------------------------------------------------- add files

AddFilesDialog::AddFilesDialog(Rundown *rd, const QDate &day, std::optional<qint64> afterSelectedEnd,
			       std::optional<qint64> afterLastEnd, const QStringList &initial, QWidget *parent)
	: QDialog(parent), m_rd(rd), m_day(day), m_selEnd(afterSelectedEnd), m_lastEnd(afterLastEnd)
{
	setWindowTitle("Add files");
	setMinimumWidth(760);
	setMinimumHeight(460);
	m_table = new QTableWidget(0, 6);
	m_table->setHorizontalHeaderLabels({"File", "File length", "In", "Out (0 = end)", "Plays", "Air time"});
	m_table->setShowGrid(false);
	m_table->setAlternatingRowColors(true);
	m_table->setSelectionMode(QAbstractItemView::NoSelection);
	m_table->verticalHeader()->hide();
	m_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
	for (int c = 1; c < 6; ++c)
		m_table->horizontalHeader()->setSectionResizeMode(c, QHeaderView::ResizeToContents);
	auto *pickBtn = new QPushButton("Choose files...");
	connect(pickBtn, &QPushButton::clicked, this, &AddFilesDialog::pick);

	m_mode = new QComboBox;
	if (m_selEnd)
		m_mode->addItem("After the selected row", 0);
	if (m_lastEnd)
		m_mode->addItem("After the last item of the day", 1);
	m_mode->addItem("At this time", 2);
	m_time = timeEdit(QTime(12, 0));
	m_time->setEnabled(m_mode->currentData().toInt() == 2);
	connect(m_mode, &QComboBox::currentIndexChanged, this, [this]() {
		m_time->setEnabled(m_mode->currentData().toInt() == 2);
		recompute();
	});
	connect(m_time, &QTimeEdit::timeChanged, this, &AddFilesDialog::recompute);

	auto *form = new QFormLayout;
	form->addRow("Start", m_mode);
	form->addRow("Time", m_time);
	auto *bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
	m_ok = bb->button(QDialogButtonBox::Ok);
	m_wait = new QTimer(this);
	m_wait->setSingleShot(true);
	connect(m_wait, &QTimer::timeout, this, [this]() {
		m_waitOver = true;
		recompute();
	});
	connect(bb, &QDialogButtonBox::accepted, this, [this]() {
		QStringList bad;
		for (const FileEntry &e : m_entries) {
			if (e.fileLengthMs <= 0)
				continue; // not read or unreadable: the dock tells the operator to set the length in Edit
			if (e.outMs > e.fileLengthMs)
				bad << QFileInfo(e.path).fileName() + ": Out is past the end of the file";
			else if (e.inMs >= (e.outMs > 0 ? e.outMs : e.fileLengthMs))
				bad << QFileInfo(e.path).fileName() + ": In must be before Out";
		}
		if (!bad.isEmpty()) {
			QMessageBox::warning(this, "Add files", "Fix these first:\n\n" + bad.join("\n"));
			return;
		}
		accept();
	});
	connect(bb, &QDialogButtonBox::rejected, this, &QDialog::reject);
	auto *lay = new QVBoxLayout(this);
	lay->addWidget(new QLabel("Files are added one after another, each starting when the previous one ends. "
				  "Set In and Out to play only part of a file. Times are in " +
				  rd->zone().displayName(QDateTime::currentDateTime(), QTimeZone::LongName) + "."));
	lay->addWidget(m_table, 1);
	lay->addWidget(pickBtn);
	lay->addLayout(form);
	lay->addWidget(bb);
	addPaths(initial);
}

void AddFilesDialog::pick()
{
	addPaths(QFileDialog::getOpenFileNames(this, "Choose video files", QString(), kMediaFilter));
}

void AddFilesDialog::addPaths(const QStringList &paths)
{
	if (!paths.isEmpty()) {
		m_waitOver = false;
		m_wait->start(20000); // counted from the last files picked
	}
	for (const QString &path : paths) {
		FileEntry e;
		e.path = path;
		m_entries.append(e);
		const int row = m_entries.size() - 1;
		m_building = true;
		m_table->setRowCount(m_entries.size());
		m_table->setItem(row, 0, new QTableWidgetItem(QFileInfo(path).fileName()));
		m_table->item(row, 0)->setToolTip(QDir::toNativeSeparators(path));
		for (int c : {1, 4, 5})
			m_table->setItem(row, c, new QTableWidgetItem);
		auto *in = timeEdit(QTime(0, 0));
		auto *out = timeEdit(QTime(0, 0));
		in->setToolTip("Where in the file the picture starts");
		out->setToolTip("Where in the file the picture stops. 00:00:00 means to the end");
		m_table->setCellWidget(row, 2, in);
		m_table->setCellWidget(row, 3, out);
		m_building = false;
		auto changed = [this, in, out]() {
			if (m_building)
				return;
			for (int r = 0; r < m_entries.size(); ++r)
				if (m_table->cellWidget(r, 2) == in || m_table->cellWidget(r, 3) == out) {
					m_entries[r].inMs = timeToMs(static_cast<QTimeEdit *>(m_table->cellWidget(r, 2))->time());
					m_entries[r].outMs = timeToMs(static_cast<QTimeEdit *>(m_table->cellWidget(r, 3))->time());
				}
			recompute();
		};
		connect(in, &QTimeEdit::timeChanged, this, changed);
		connect(out, &QTimeEdit::timeChanged, this, changed);
		MediaProbe::probe(path, this, [this, row, path](qint64 ms) {
			if (row < m_entries.size() && m_entries[row].path == path) {
				m_entries[row].fileLengthMs = ms > 0 ? ms : -1; // -1: could not be read
				recompute();
			}
		});
	}
	recompute();
}

qint64 AddFilesDialog::startMs() const
{
	switch (m_mode->currentData().toInt()) {
	case 0:
		return *m_selEnd;
	case 1:
		return *m_lastEnd;
	default:
		return m_rd->toMs(m_day, m_time->time());
	}
}

// Every row again: file length, what plays, and when it airs, chained from the start.
void AddFilesDialog::recompute()
{
	m_building = true;
	// OK before the lengths are known would add the files with no length, all at the same start.
	bool reading = false;
	for (const FileEntry &e : m_entries)
		reading = reading || e.fileLengthMs == 0;
	if (m_ok) {
		m_ok->setEnabled(!reading || m_waitOver);
		m_ok->setText(reading && !m_waitOver ? "Reading lengths..." : "OK");
	}
	qint64 cursor = startMs();
	for (int r = 0; r < m_entries.size(); ++r) {
		const FileEntry &e = m_entries[r];
		FileEntry e2 = e;
		if (e2.fileLengthMs < 0)
			e2.fileLengthMs = 0;
		m_table->item(r, 1)->setText(e.fileLengthMs > 0 ? formatLength(e.fileLengthMs)
						 : e.fileLengthMs < 0 ? "unreadable" : "reading...");
		const qint64 play = e2.playLenMs();
		QString plays, airs;
		if (play > 0) {
			plays = formatLength(play);
			airs = airsText(m_rd, cursor, cursor + play, m_day);
			cursor += play;
		} else if (e.fileLengthMs == 0) {
			plays = "...";
		} else {
			plays = "set length in Edit";
			airs = airsText(m_rd, cursor, cursor, m_day) + " (no length)";
		}
		m_table->item(r, 4)->setText(plays);
		m_table->item(r, 5)->setText(airs);
		if (e.fileLengthMs > 0 && e.outMs > e.fileLengthMs)
			m_table->item(r, 4)->setText("Out is past the end of the file");
		else if (e.fileLengthMs > 0 && e.inMs >= (e.outMs > 0 ? e.outMs : e.fileLengthMs))
			m_table->item(r, 4)->setText("In must be before Out");
	}
	m_building = false;
}

// ------------------------------------------------------------------------------------------ copy

CopyDialog::CopyDialog(Rundown *rd, const QDate &sourceDay, bool range, QWidget *parent)
	: QDialog(parent), m_rd(rd), m_source(sourceDay), m_range(range)
{
	setWindowTitle(range ? "Copy time range" : "Copy day");
	setMinimumWidth(480);
	auto *form = new QFormLayout;
	form->addRow("From day", new QLabel(sourceDay.toString("dddd d MMMM yyyy")));
	if (range) {
		m_from = timeEdit(QTime(8, 0));
		m_to = timeEdit(QTime(12, 0));
		form->addRow("Items starting from", m_from);
		form->addRow("Up to (not including)", m_to);
	}
	m_pickRange = new QRadioButton("Pick the days: from a first to a last day, on these weekdays");
	m_repeat = new QRadioButton("Repeat: every N days after this one, until a date");
	m_pickRange->setChecked(true);
	{
		auto *g1 = new QButtonGroup(this);
		g1->addButton(m_pickRange);
		g1->addButton(m_repeat);
	}
	form->addRow(m_pickRange);

	m_first = dateEdit(sourceDay.addDays(1));
	m_last = dateEdit(sourceDay.addDays(1));
	form->addRow("Copy to, first day", m_first);
	form->addRow("Copy to, last day", m_last);

	auto *days = new QWidget;
	auto *dl = new QHBoxLayout(days);
	dl->setContentsMargins(0, 0, 0, 0);
	for (int i = 0; i < 7; ++i) {
		m_dow[i] = new QCheckBox(QLocale().dayName(i + 1, QLocale::ShortFormat));
		m_dow[i]->setChecked(true);
		dl->addWidget(m_dow[i]);
		connect(m_dow[i], &QCheckBox::toggled, this, &CopyDialog::updateSummary);
	}
	form->addRow("On these weekdays", days);

	form->addRow(m_repeat);
	m_every = new QSpinBox;
	m_every->setRange(1, 365);
	m_every->setValue(7);
	m_every->setSuffix(" day(s)  (7 = the same weekday every week)");
	m_until = dateEdit(sourceDay.addDays(28));
	form->addRow("Repeat every", m_every);
	form->addRow("Repeat until (included)", m_until);

	if (range) {
		m_useNewStart = new QCheckBox("Move the start of the range to a new time");
		m_newStart = timeEdit(QTime(20, 0));
		m_newStart->setEnabled(false);
		connect(m_useNewStart, &QCheckBox::toggled, m_newStart, &QWidget::setEnabled);
		form->addRow(m_useNewStart, m_newStart);
	}

	m_replace = new QRadioButton(range ? "Replace: remove what starts in the same time range on the target days first"
					   : "Replace: empty the target days first");
	m_add = new QRadioButton("Add: keep what is already on the target days");
	m_replace->setChecked(true);
	{
		auto *g2 = new QButtonGroup(this);
		g2->addButton(m_replace);
		g2->addButton(m_add);
	}
	m_summary = new QLabel;
	m_summary->setWordWrap(true);

	auto *bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
	connect(bb, &QDialogButtonBox::accepted, this, &QDialog::accept);
	connect(bb, &QDialogButtonBox::rejected, this, &QDialog::reject);
	auto *lay = new QVBoxLayout(this);
	lay->addLayout(form);
	lay->addWidget(m_replace);
	lay->addWidget(m_add);
	lay->addWidget(m_summary);
	lay->addWidget(bb);
	connect(m_first, &QDateEdit::dateChanged, this, [this](const QDate &d) {
		if (m_last->date() < d)
			m_last->setDate(d);
		updateSummary();
	});
	connect(m_last, &QDateEdit::dateChanged, this, &CopyDialog::updateSummary);
	connect(m_until, &QDateEdit::dateChanged, this, &CopyDialog::updateSummary);
	connect(m_every, qOverload<int>(&QSpinBox::valueChanged), this, &CopyDialog::updateSummary);
	connect(m_pickRange, &QRadioButton::toggled, this, &CopyDialog::modeChanged);
	modeChanged();
}

void CopyDialog::modeChanged()
{
	const bool rep = m_repeat->isChecked();
	m_first->setEnabled(!rep);
	m_last->setEnabled(!rep);
	for (QCheckBox *c : m_dow)
		c->setEnabled(!rep);
	m_every->setEnabled(rep);
	m_until->setEnabled(rep);
	updateSummary();
}

QList<QDate> CopyDialog::targets() const
{
	if (m_repeat->isChecked())
		return Rundown::repeatDates(m_source.addDays(m_every->value()), m_every->value(), m_until->date(), 400);
	QList<QDate> out;
	for (QDate d = m_first->date(); d <= m_last->date() && out.size() < 400; d = d.addDays(1))
		if (m_dow[d.dayOfWeek() - 1]->isChecked())
			out << d;
	return out;
}

void CopyDialog::updateSummary()
{
	const QList<QDate> t = targets();
	QString s = QString("%1 day(s) will be written").arg(t.size());
	if (!t.isEmpty())
		s += QString(", from %1 to %2").arg(t.first().toString("ddd d MMM yyyy"), t.last().toString("ddd d MMM yyyy"));
	if (t.size() >= 400)
		s += " (the most one copy writes is 400 days)";
	m_summary->setText(s + ".");
}

Rundown::CopyMode CopyDialog::mode() const
{
	return m_replace->isChecked() ? Rundown::CopyMode::Replace : Rundown::CopyMode::Add;
}

QTime CopyDialog::from() const
{
	return m_range ? m_from->time() : QTime(0, 0);
}

QTime CopyDialog::to() const
{
	return m_range ? m_to->time() : QTime(0, 0);
}

std::optional<QTime> CopyDialog::targetStart() const
{
	if (m_range && m_useNewStart->isChecked())
		return m_newStart->time();
	return std::nullopt;
}

// ------------------------------------------------------------------------------------ copy week

static QString dayList(const QList<DayMap> &l, int maxShown = 12)
{
	QStringList parts;
	for (const DayMap &m : l) {
		if (parts.size() >= maxShown) {
			parts << QString("and %1 more").arg(l.size() - maxShown);
			break;
		}
		parts << m.from.toString("d MMM");
	}
	return parts.join(", ");
}

CopyWeekDialog::CopyWeekDialog(Rundown *rd, const QDate &startDay, QWidget *parent) : QDialog(parent), m_rd(rd)
{
	setWindowTitle("Copy week");
	setMinimumWidth(500);
	m_start = dateEdit(startDay);
	m_block = new QLabel;
	m_weeks = new QSpinBox;
	m_weeks->setRange(1, 104);
	m_weeks->setValue(4);
	m_weeks->setSuffix(" week(s)");
	m_until = dateEdit(startDay.addDays(28));
	m_count = new QRadioButton("Onto the following");
	m_untilRadio = new QRadioButton("Every week until (a week is copied when it starts on or before this day)");
	m_count->setChecked(true);
	m_replace = new QRadioButton("Replace: empty the 7 days of each target week first");
	m_add = new QRadioButton("Add: keep what is already in the target weeks");
	m_replace->setChecked(true);
	{
		auto *g1 = new QButtonGroup(this);
		g1->addButton(m_count);
		g1->addButton(m_untilRadio);
		auto *g2 = new QButtonGroup(this);
		g2->addButton(m_replace);
		g2->addButton(m_add);
	}
	m_summary = new QLabel;
	m_summary->setWordWrap(true);
	m_block->setWordWrap(true);

	auto *form = new QFormLayout;
	form->addRow("The week starts on", m_start);
	form->addRow("", m_block);
	auto *cw = new QWidget;
	auto *cl = new QHBoxLayout(cw);
	cl->setContentsMargins(0, 0, 0, 0);
	cl->addWidget(m_count);
	cl->addWidget(m_weeks);
	cl->addStretch(1);
	form->addRow(cw);
	form->addRow(m_untilRadio);
	form->addRow("Until (included)", m_until);

	m_buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
	connect(m_buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
	connect(m_buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	auto *lay = new QVBoxLayout(this);
	lay->addLayout(form);
	lay->addWidget(m_replace);
	lay->addWidget(m_add);
	lay->addWidget(m_summary);
	lay->addWidget(m_buttons);
	for (auto *w : {m_start, m_until})
		connect(w, &QDateEdit::dateChanged, this, &CopyWeekDialog::updateSummary);
	connect(m_weeks, qOverload<int>(&QSpinBox::valueChanged), this, &CopyWeekDialog::updateSummary);
	connect(m_count, &QRadioButton::toggled, this, &CopyWeekDialog::updateSummary);
	connect(m_replace, &QRadioButton::toggled, this, &CopyWeekDialog::updateSummary);
	updateSummary();
}

QDate CopyWeekDialog::blockStart() const
{
	return m_start->date();
}

QList<QDate> CopyWeekDialog::targets() const
{
	return Rundown::weekTargets(m_start->date(), m_count->isChecked() ? m_weeks->value() : 0, m_until->date());
}

Rundown::CopyMode CopyWeekDialog::mode() const
{
	return m_replace->isChecked() ? Rundown::CopyMode::Replace : Rundown::CopyMode::Add;
}

void CopyWeekDialog::updateSummary()
{
	m_weeks->setEnabled(m_count->isChecked());
	m_until->setEnabled(!m_count->isChecked());
	const QDate s = m_start->date();
	const int n = m_rd->itemsInRange(m_rd->dayStartMs(s), m_rd->dayStartMs(s.addDays(7))).size();
	m_block->setText(QString("The block is %1 to %2 (7 days, %3 item(s)).")
				 .arg(s.toString("ddd d MMM yyyy"), s.addDays(6).toString("ddd d MMM yyyy")).arg(n));
	const QList<QDate> t = targets();
	QString txt;
	if (t.isEmpty()) {
		txt = "No target week yet: pick a later date or at least one week.";
	} else {
		int removes = 0;
		if (mode() == Rundown::CopyMode::Replace)
			for (const QDate &d : t)
				removes += m_rd->itemsInRange(m_rd->dayStartMs(d), m_rd->dayStartMs(d.addDays(7))).size();
		txt = QString("%1 week(s) will be written, %2 to %3 (the last week ends %4), %5 item(s) in all.")
			      .arg(t.size()).arg(t.first().toString("ddd d MMM"), t.last().toString("ddd d MMM yyyy"),
						 t.last().addDays(6).toString("ddd d MMM yyyy")).arg(n * t.size());
		if (mode() == Rundown::CopyMode::Replace)
			txt += QString(" Replace removes %1 item(s) that are there now.").arg(removes);
		if (n == 0)
			txt += " That week has no items, so nothing would be written.";
	}
	m_summary->setText(txt);
	m_buttons->button(QDialogButtonBox::Ok)->setEnabled(!t.isEmpty() && n > 0);
}

// ----------------------------------------------------------------------------------- copy month

CopyMonthDialog::CopyMonthDialog(Rundown *rd, const QDate &anyDay, QWidget *parent) : QDialog(parent), m_rd(rd)
{
	setWindowTitle("Copy month");
	setMinimumWidth(540);
	m_month = new QDateEdit(QDate(anyDay.year(), anyDay.month(), 1));
	m_month->setDisplayFormat("MMMM yyyy");
	m_month->setCalendarPopup(true);
	m_months = new QSpinBox;
	m_months->setRange(1, 24);
	m_months->setValue(3);
	m_months->setSuffix(" month(s)");
	m_info = new QLabel;
	m_info->setWordWrap(true);

	m_dates = new QRadioButton("Same dates: the 5th goes onto the 5th");
	m_weekdays = new QRadioButton("Same weekdays: the 2nd Tuesday goes onto the 2nd Tuesday");
	m_dates->setChecked(true);
	auto *dHelp = new QLabel("Every day keeps its date number, whatever weekday that is. A 29th, 30th or 31st that "
				 "the target month does not have is skipped and listed.");
	auto *wHelp = new QLabel("Every day keeps its weekday and its place in the month (1st, 2nd, 3rd, 4th or 5th of that "
				 "weekday), so a Tuesday show stays on a Tuesday. A 5th Monday, Tuesday and so on that the target "
				 "month does not have is skipped and listed.");
	for (auto *l : {dHelp, wHelp}) {
		l->setWordWrap(true);
		l->setContentsMargins(22, 0, 0, 4);
		QPalette pal = l->palette();
		pal.setColor(QPalette::WindowText, pal.color(QPalette::PlaceholderText));
		l->setPalette(pal);
	}
	m_replace = new QRadioButton("Replace: empty each whole target month first");
	m_add = new QRadioButton("Add: keep what is already in the target months");
	m_replace->setChecked(true);
	{
		auto *g1 = new QButtonGroup(this);
		g1->addButton(m_dates);
		g1->addButton(m_weekdays);
		auto *g2 = new QButtonGroup(this);
		g2->addButton(m_replace);
		g2->addButton(m_add);
	}
	m_summary = new QLabel;
	m_summary->setWordWrap(true);

	auto *form = new QFormLayout;
	form->addRow("Copy the month", m_month);
	form->addRow("", m_info);
	form->addRow("Onto the following", m_months);
	m_buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
	connect(m_buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
	connect(m_buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	auto *lay = new QVBoxLayout(this);
	lay->addLayout(form);
	lay->addWidget(m_dates);
	lay->addWidget(dHelp);
	lay->addWidget(m_weekdays);
	lay->addWidget(wHelp);
	lay->addWidget(m_replace);
	lay->addWidget(m_add);
	lay->addWidget(m_summary);
	lay->addWidget(m_buttons);
	connect(m_month, &QDateEdit::dateChanged, this, &CopyMonthDialog::updateSummary);
	connect(m_months, qOverload<int>(&QSpinBox::valueChanged), this, &CopyMonthDialog::updateSummary);
	connect(m_dates, &QRadioButton::toggled, this, &CopyMonthDialog::updateSummary);
	connect(m_replace, &QRadioButton::toggled, this, &CopyMonthDialog::updateSummary);
	updateSummary();
}

QDate CopyMonthDialog::sourceMonth() const
{
	return QDate(m_month->date().year(), m_month->date().month(), 1);
}

QList<QDate> CopyMonthDialog::targets() const
{
	return Rundown::monthTargets(sourceMonth(), m_months->value());
}

MonthAlign CopyMonthDialog::align() const
{
	return m_dates->isChecked() ? MonthAlign::SameDates : MonthAlign::SameWeekdays;
}

Rundown::CopyMode CopyMonthDialog::mode() const
{
	return m_replace->isChecked() ? Rundown::CopyMode::Replace : Rundown::CopyMode::Add;
}

void CopyMonthDialog::updateSummary()
{
	const QDate s = sourceMonth();
	const int n = m_rd->itemsInRange(m_rd->dayStartMs(s), m_rd->dayStartMs(s.addMonths(1))).size();
	m_info->setText(QString("%1 has %2 item(s).").arg(s.toString("MMMM yyyy")).arg(n));
	const QList<QDate> t = targets();
	QStringList lines;
	int placed = 0, removes = 0;
	for (const QDate &tm : t) {
		const MonthMapping mm = Rundown::mapMonth(s, tm, align());
		QList<DayMap> lost;
		for (const DayMap &m : mm.maps)
			placed += m_rd->itemsOnDay(m.from).size();
		for (const DayMap &m : mm.skipped)
			if (!m_rd->itemsOnDay(m.from).isEmpty())
				lost << m;
		if (mode() == Rundown::CopyMode::Replace)
			removes += m_rd->itemsInRange(m_rd->dayStartMs(tm), m_rd->dayStartMs(tm.addMonths(1))).size();
		if (!lost.isEmpty())
			lines << QString("Skipped for %1: %2 (no matching day there)").arg(tm.toString("MMMM yyyy"), dayList(lost));
	}
	QString txt = QString("%1 month(s) will be written (%2 to %3), %4 item(s) in all.")
			      .arg(t.size()).arg(t.first().toString("MMM yyyy"), t.last().toString("MMM yyyy")).arg(placed);
	if (mode() == Rundown::CopyMode::Replace)
		txt += QString(" Replace removes %1 item(s) that are there now.").arg(removes);
	if (!lines.isEmpty())
		txt += "\n" + lines.join("\n");
	if (n == 0)
		txt += "\nThat month has no items, so nothing would be written.";
	m_summary->setText(txt);
	m_buttons->button(QDialogButtonBox::Ok)->setEnabled(n > 0);
}

QString monthCopyReport(const CopyReport &rep, int months)
{
	QString s = QString("Copied %1 item(s) onto %2 month(s).").arg(rep.copied).arg(months);
	if (!rep.skipped.isEmpty()) {
		s += "\n\nSkipped, because the target month has no such day:";
		QString last;
		for (const DayMap &m : rep.skipped) {
			const QString key = m.to.toString("MMMM yyyy");
			if (key != last) {
				s += "\n" + key + ": ";
				last = key;
			} else {
				s += ", ";
			}
			s += m.from.toString("d MMM");
		}
	}
	return s;
}

// -------------------------------------------------------------------------------------- destinations

static void grey(QLabel *l)
{
	QPalette pal = l->palette();
	pal.setColor(QPalette::WindowText, pal.color(QPalette::PlaceholderText));
	l->setPalette(pal);
}

DestinationDialog::DestinationDialog(const Destination &d, QWidget *parent) : QDialog(parent), m_dest(d)
{
	setWindowTitle(d.name.isEmpty() ? "Add a destination" : "Edit destination");
	setMinimumWidth(520);
	m_net = new QNetworkAccessManager(this);
	m_name = new QLineEdit(d.name);
	m_name->setPlaceholderText("For example EVO TV");
	m_url = new QLineEdit(d.baseUrl);
	m_url->setPlaceholderText("https://example.com");
	m_key = new QLineEdit;
	m_key->setEchoMode(QLineEdit::Password);
	m_key->setPlaceholderText(d.keyEnc.isEmpty() ? "Paste the playout key from the website"
						     : (d.keyLast4.isEmpty() ? QString("Saved. Type a new key to replace it.")
									     : "Saved, ends in " + d.keyLast4 + ". Type a new key to replace it."));
	m_stream = new QLineEdit(d.legacyStreamId);
	m_enabled = new QCheckBox("Send to this destination");
	m_enabled->setChecked(d.enabled);
	m_schedule = new QCheckBox("Send the schedule");
	m_schedule->setChecked(d.sendSchedule && !d.legacy);
	m_now = new QCheckBox("Send what is on air now (only while OBS is streaming)");
	m_now->setChecked(d.sendNowAiring);
	m_library = new QCheckBox("Share the media list (names and lengths of the files in the shared folders, never the videos)");
	m_library->setChecked(d.shareLibrary || d.twoWaySync);
	m_sync = new QCheckBox("Two-way sync: the website and this schedule follow each other (the latest change wins)");
	m_sync->setChecked(d.twoWaySync);
	connect(m_sync, &QCheckBox::toggled, this, [this](bool on) {
		if (on) {
			m_library->setChecked(true); // the website needs the file names and the OBS scenes to place programmes
			m_schedule->setChecked(false);
		}
		m_library->setEnabled(!on);
		m_schedule->setEnabled(!on);
		m_days->setEnabled(true);
	});
	m_days = new QSpinBox;
	m_days->setRange(1, Destination::kMaxDays);
	m_days->setValue(d.daysAhead);
	m_days->setSuffix(" days");
	m_result = new QLabel;
	m_result->setWordWrap(true);
	m_result->setTextFormat(Qt::PlainText);
	m_test = new QPushButton("Test connection");
	connect(m_test, &QPushButton::clicked, this, &DestinationDialog::testConnection);

	auto *form = new QFormLayout;
	form->addRow("Name", m_name);
	form->addRow("Website address", m_url);
	form->addRow("Playout key", m_key);
	if (d.legacy)
		form->addRow("Stream id", m_stream);
	form->addRow("", m_enabled);
	form->addRow("", m_schedule);
	form->addRow("Days ahead to send", m_days);
	form->addRow("", m_now);
	form->addRow("", m_library);
	form->addRow("", m_sync);
	auto *syncNote = new QLabel("With two-way sync on, the schedule is not sent as a one-way window any more: changes made on the website "
				    "appear here, changes made here appear there, and per programme the latest change wins. Days ahead is how far "
				    "ahead the two are compared. The key needs the library and sync permissions (Test connection lists them).");
	syncNote->setWordWrap(true);
	grey(syncNote);
	form->addRow("", syncNote);
	auto *testRow = new QHBoxLayout;
	testRow->addWidget(m_test);
	testRow->addWidget(m_result, 1);
	form->addRow("", testRow);
	if (m_sync->isChecked()) {
		m_library->setEnabled(false);
		m_schedule->setEnabled(false);
	}
	if (d.legacy) {
		m_schedule->setEnabled(false);
		m_days->setEnabled(false);
		m_test->setEnabled(false);
		m_library->setEnabled(false);
		m_sync->setEnabled(false);
		auto *note = new QLabel("This is the connection from the first version of the plugin. It only tells EVO TV what is on air, "
					"the way it always did. To send the schedule too, add a new destination with a playout key.");
		note->setWordWrap(true);
		grey(note);
		form->addRow("", note);
	}
	auto *bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
	connect(bb, &QDialogButtonBox::accepted, this, &DestinationDialog::accept);
	connect(bb, &QDialogButtonBox::rejected, this, &QDialog::reject);
	auto *lay = new QVBoxLayout(this);
	lay->addLayout(form);
	lay->addWidget(bb);
}

void DestinationDialog::testConnection()
{
	QString why;
	if (!Publish::baseUrlAllowed(m_url->text(), &why)) {
		m_result->setText(why);
		return;
	}
	const QString key = m_key->text().trimmed().isEmpty() ? m_dest.key() : m_key->text().trimmed();
	if (key.isEmpty()) {
		m_result->setText("Paste the playout key first.");
		return;
	}
	const quint64 gen = ++m_testGen;
	m_result->setText("Testing...");
	m_test->setEnabled(false);
	PlayoutHttp::send(*m_net, this, "GET", Publish::endpoint(m_url->text(), "/api/playout/v1/whoami"), key, {},
			  [this, gen](const HttpResult &r) {
				  if (gen != m_testGen)
					  return;
				  m_test->setEnabled(true);
				  const Publish::Envelope env = Publish::parseEnvelope(r.status, r.body);
				  if (env.ok) {
					  m_scopes = Sync::scopesOf(env.data);
					  QString t = Publish::whoamiText(env);
					  if (!m_scopes.isEmpty())
						  t += ". This key may: " + m_scopes.join(", ");
					  if (m_sync->isChecked() && !m_scopes.isEmpty() && !m_scopes.contains("sync"))
						  t += ". It cannot sync the schedule: ask for a key with the sync permission.";
					  else if ((m_library->isChecked() || m_sync->isChecked()) && !m_scopes.isEmpty() && !m_scopes.contains("library"))
						  t += ". It cannot share the media list: ask for a key with the library permission.";
					  m_result->setText(t);
				  } else {
					  m_result->setText(Publish::failureText(r.status, r.networkError, r.networkMessage, env));
				  }
			  },
			  10000);
}

void DestinationDialog::accept()
{
	const QString url = m_url->text().trimmed();
	if (!m_dest.legacy) {
		QString why;
		if (!Publish::baseUrlAllowed(url, &why)) {
			QMessageBox::warning(this, "EVO TV Playout", why);
			return;
		}
		if (m_key->text().trimmed().isEmpty() && m_dest.keyEnc.isEmpty()) {
			QMessageBox::warning(this, "EVO TV Playout", "Paste the playout key from the website. It is kept encrypted on this PC.");
			return;
		}
	}
	QString name = m_name->text().trimmed();
	if (name.isEmpty())
		name = QUrl(url).host();
	if (name.isEmpty())
		name = "Destination";
	m_dest.name = name;
	m_dest.baseUrl = url;
	if (!m_key->text().trimmed().isEmpty())
		m_dest.setKey(m_key->text());
	if (m_dest.legacy)
		m_dest.legacyStreamId = m_stream->text().trimmed();
	m_dest.enabled = m_enabled->isChecked();
	m_dest.sendSchedule = m_dest.legacy ? false : m_schedule->isChecked();
	m_dest.sendNowAiring = m_now->isChecked();
	m_dest.twoWaySync = !m_dest.legacy && m_sync->isChecked();
	m_dest.shareLibrary = !m_dest.legacy && (m_library->isChecked() || m_dest.twoWaySync);
	if (m_dest.twoWaySync)
		m_dest.sendSchedule = false; // the v1 window is replaced by the sync
	m_dest.daysAhead = m_days->value();
	if (m_dest.id.isEmpty())
		m_dest.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
	QDialog::accept();
}

// -------------------------------------------------------------------------------------- settings

static QString destLine(const Destination &d)
{
	QStringList what;
	if (d.twoWaySync)
		what << QString("two-way sync %1 days").arg(d.daysAhead);
	else if (d.sendSchedule && !d.legacy)
		what << QString("schedule %1 days").arg(d.daysAhead);
	if (d.shareLibrary && !d.twoWaySync)
		what << "media list";
	if (d.sendNowAiring)
		what << "now airing";
	QString s = d.name + "   " + d.baseUrl;
	if (d.legacy)
		s += "   (from the first version, now airing only)";
	else if (!d.keyLast4.isEmpty())
		s += "   key ends in " + d.keyLast4;
	s += "   " + (what.isEmpty() ? QString("sends nothing") : what.join(", "));
	if (!d.enabled)
		s += "   OFF";
	return s;
}

SettingsDialog::SettingsDialog(Settings &s, QWidget *parent) : QDialog(parent), m_folders(s.sharedFolders), m_dests(s.destinations)
{
	setWindowTitle("EVO TV Playout settings");
	setMinimumWidth(620);
	m_filler = new QLineEdit(s.fillerPath);
	auto *browse = new QPushButton("Browse");
	connect(browse, &QPushButton::clicked, this, &SettingsDialog::browse);
	auto *fw = new QWidget;
	auto *fl = new QHBoxLayout(fw);
	fl->setContentsMargins(0, 0, 0, 0);
	fl->addWidget(m_filler, 1);
	fl->addWidget(browse);
	m_fillerTitle = new QLineEdit(s.fillerTitle);

	auto *form = new QFormLayout;
	form->addRow("Filler video (loops in gaps)", fw);
	form->addRow("Filler title", m_fillerTitle);

	// Destinations
	m_destList = new QListWidget;
	m_destList->setMinimumHeight(90);
	m_destList->setWordWrap(true);
	m_destList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	auto *add = new QPushButton("Add");
	auto *edit = new QPushButton("Edit");
	auto *rem = new QPushButton("Remove");
	connect(add, &QPushButton::clicked, this, &SettingsDialog::addDest);
	connect(edit, &QPushButton::clicked, this, &SettingsDialog::editDest);
	connect(rem, &QPushButton::clicked, this, &SettingsDialog::removeDest);
	connect(m_destList, &QListWidget::itemDoubleClicked, this, [this]() { editDest(); });
	auto *db = new QVBoxLayout;
	db->addWidget(add);
	db->addWidget(edit);
	db->addWidget(rem);
	db->addStretch(1);
	auto *dw = new QWidget;
	auto *dl = new QHBoxLayout(dw);
	dl->setContentsMargins(0, 0, 0, 0);
	dl->addWidget(m_destList, 1);
	dl->addLayout(db);
	auto *destHelp = new QLabel("Websites that get the schedule and what is on air. Any website that follows the open playout "
				    "contract works (docs/PLAYOUT-API.md). For evotv.co: create a playout key in the EVO TV admin, "
				    "paste it here and press Test connection.");
	destHelp->setWordWrap(true);
	grey(destHelp);
	form->addRow("Send to websites", dw);
	form->addRow("", destHelp);
	fillDests();

	// Shared folders: the only files a website is ever told about
	m_folderList = new QListWidget;
	m_folderList->setMinimumHeight(70);
	m_folderList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	auto *fadd = new QPushButton("Add folder");
	auto *frem = new QPushButton("Remove");
	connect(fadd, &QPushButton::clicked, this, &SettingsDialog::addFolder);
	connect(frem, &QPushButton::clicked, this, &SettingsDialog::removeFolder);
	auto *fb = new QVBoxLayout;
	fb->addWidget(fadd);
	fb->addWidget(frem);
	fb->addStretch(1);
	auto *fw2 = new QWidget;
	auto *fl2 = new QHBoxLayout(fw2);
	fl2->setContentsMargins(0, 0, 0, 0);
	fl2->addWidget(m_folderList, 1);
	fl2->addLayout(fb);
	auto *folderHelp = new QLabel("Folders whose videos the website may list and schedule. Only the file names, lengths and the path "
				      "inside the folder are shared, never the videos and never where the folder is on this PC. A website "
				      "that you turned Share the media list on for receives this list.");
	folderHelp->setWordWrap(true);
	grey(folderHelp);
	form->addRow("Shared folders", fw2);
	form->addRow("", folderHelp);
	fillFolders();

	// XMLTV
	m_xmlOn = new QCheckBox("Also save the schedule as an XMLTV file");
	m_xmlOn->setChecked(s.xmltvOn);
	m_xmlFolder = new QLineEdit(s.xmltvFolder);
	auto *xb = new QPushButton("Browse");
	connect(xb, &QPushButton::clicked, this, &SettingsDialog::browseXmltv);
	auto *xw = new QWidget;
	auto *xl = new QHBoxLayout(xw);
	xl->setContentsMargins(0, 0, 0, 0);
	xl->addWidget(m_xmlFolder, 1);
	xl->addWidget(xb);
	m_xmlChannel = new QLineEdit(s.xmltvChannel);
	m_xmlDays = new QSpinBox;
	m_xmlDays->setRange(1, Destination::kMaxDays);
	m_xmlDays->setValue(s.xmltvDays);
	m_xmlDays->setSuffix(" days");
	form->addRow("XMLTV", m_xmlOn);
	form->addRow("XMLTV folder", xw);
	form->addRow("XMLTV channel name", m_xmlChannel);
	form->addRow("XMLTV days ahead", m_xmlDays);

	m_restart = new QCheckBox("Start streaming again after a crash or power cut");
	m_restart->setChecked(s.restartAfterCrash);
	m_startup = new QCheckBox("Open OBS when Windows starts");
	m_startup->setChecked(s.startWithWindows);
	auto *recHelp = new QLabel("If OBS was streaming when it stopped without a clean stop, it starts streaming again by "
				   "itself once automation has put the right item on air. The program always follows the clock, so "
				   "it picks up where the schedule is now. The startup shortcut goes in your own Startup folder "
				   "(no admin rights); unticking the box removes it. It opens OBS with --disable-shutdown-check (no "
				   "safe mode question after a crash) and, while automation is on, --startstreaming.");
	recHelp->setWordWrap(true);
	grey(recHelp);
	form->addRow("Recovery", m_restart);
	form->addRow("", m_startup);
	form->addRow("", recHelp);
	auto *bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
	connect(bb, &QDialogButtonBox::accepted, this, &QDialog::accept);
	connect(bb, &QDialogButtonBox::rejected, this, &QDialog::reject);
	// The form scrolls and OK / Cancel stay below it, always on screen: with shared folders the form is taller than a
	// 1080 pixel screen (seen on 8 December 2026: OK and Cancel were under the bottom edge).
	auto *body = new QWidget;
	body->setLayout(form);
	auto *scroll = new QScrollArea;
	scroll->setWidget(body);
	scroll->setWidgetResizable(true);
	scroll->setFrameShape(QFrame::NoFrame);
	scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	auto *lay = new QVBoxLayout(this);
	lay->addWidget(scroll, 1);
	lay->addWidget(bb);
	const QScreen *screen = parent && parent->screen() ? parent->screen() : QGuiApplication::primaryScreen();
	const int room = screen ? screen->availableGeometry().height() - 80 : 900;
	resize(std::max(minimumWidth(), body->sizeHint().width() + 40), std::min(body->sizeHint().height() + bb->sizeHint().height() + 40, room));
}

void SettingsDialog::fillDests()
{
	const int row = m_destList->currentRow();
	m_destList->clear();
	for (const Destination &d : m_dests)
		m_destList->addItem(destLine(d));
	if (!m_dests.isEmpty())
		m_destList->setCurrentRow(std::clamp(row, 0, int(m_dests.size()) - 1));
}

void SettingsDialog::fillFolders()
{
	m_folderList->clear();
	for (const Sync::SharedFolder &f : m_folders)
		m_folderList->addItem(f.label + "   " + QDir::toNativeSeparators(f.path));
}

void SettingsDialog::addFolder()
{
	const QString dir = QFileDialog::getExistingDirectory(this, "Choose a folder of videos to share");
	if (dir.isEmpty())
		return;
	for (const Sync::SharedFolder &f : m_folders)
		if (Sync::foldersOverlap(f.path, dir)) {
			QMessageBox::information(this, "EVO TV Playout",
						 "That folder is the same as, inside, or around a folder already shared (" + f.label +
							 "). A file would be listed twice. Remove the other one first.");
			return;
		}
	Sync::SharedFolder f;
	f.path = QDir::cleanPath(dir);
	f.label = Sync::folderLabel(f.path);
	m_folders << f; // the id is given in apply(), where the settings remember ids of folders shared before
	fillFolders();
}

void SettingsDialog::removeFolder()
{
	const int i = m_folderList->currentRow();
	if (i < 0 || i >= m_folders.size())
		return;
	if (QMessageBox::question(this, "EVO TV Playout",
				  "Stop sharing \"" + m_folders[i].label + "\"? Websites mark its files as missing; the schedule keeps its items.") != QMessageBox::Yes)
		return;
	m_folders.removeAt(i);
	fillFolders();
}

void SettingsDialog::addDest()
{
	Destination d;
	DestinationDialog dlg(d, this);
	if (dlg.exec() == QDialog::Accepted) {
		m_dests << dlg.result();
		fillDests();
		m_destList->setCurrentRow(int(m_dests.size()) - 1);
	}
}

void SettingsDialog::editDest()
{
	const int i = m_destList->currentRow();
	if (i < 0 || i >= m_dests.size())
		return;
	DestinationDialog dlg(m_dests[i], this);
	if (dlg.exec() == QDialog::Accepted) {
		m_dests[i] = dlg.result();
		fillDests();
	}
}

void SettingsDialog::removeDest()
{
	const int i = m_destList->currentRow();
	if (i < 0 || i >= m_dests.size())
		return;
	if (QMessageBox::question(this, "EVO TV Playout", "Remove \"" + m_dests[i].name + "\"? Its key is deleted from this PC.") != QMessageBox::Yes)
		return;
	m_dests.removeAt(i);
	fillDests();
}

void SettingsDialog::browse()
{
	const QString f = QFileDialog::getOpenFileName(this, "Choose the filler video", QString(), kMediaFilter);
	if (!f.isEmpty())
		m_filler->setText(f);
}

void SettingsDialog::browseXmltv()
{
	const QString f = QFileDialog::getExistingDirectory(this, "Choose the folder for the XMLTV file", m_xmlFolder->text());
	if (!f.isEmpty())
		m_xmlFolder->setText(f);
}

void SettingsDialog::apply(Settings &s) const
{
	s.fillerPath = m_filler->text().trimmed();
	s.fillerTitle = m_fillerTitle->text().trimmed();
	s.destinations = m_dests;
	s.sharedFolders = m_folders;
	for (Sync::SharedFolder &f : s.sharedFolders)
		if (f.id.isEmpty())
			f.id = s.idForFolderPath(f.path);
	s.xmltvOn = m_xmlOn->isChecked();
	s.xmltvFolder = m_xmlFolder->text().trimmed();
	s.xmltvChannel = m_xmlChannel->text().trimmed().isEmpty() ? QString("EVO TV") : m_xmlChannel->text().trimmed();
	s.xmltvDays = m_xmlDays->value();
	s.restartAfterCrash = m_restart->isChecked();
	s.startWithWindows = m_startup->isChecked();
}
