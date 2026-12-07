#include "dialogs.hpp"
#include "media-probe.hpp"

#include <QDateTime>
#include <QDialogButtonBox>
#include <QDir>
#include <QHeaderView>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QPushButton>
#include <QVBoxLayout>
#include <obs-frontend-api.h>
#include <obs-module.h>

#include "playout-engine.hpp"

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
	if (m_item.kind == Item::File && m_item.fileLengthMs <= 0 && !m_item.path.isEmpty() && QFileInfo::exists(m_item.path))
		probeFile(m_item.path);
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
		m_item.fileLengthMs = ms;
		m_fileLen->setText(ms > 0 ? formatLength(ms) : "could not be read");
		if (ms > 0 && timeToMs(m_length->time()) == 0)
			m_length->setTime(msToTime(ms - timeToMs(m_in->time())));
		inOutChanged();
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
	connect(bb, &QDialogButtonBox::accepted, this, &QDialog::accept);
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
	setMinimumWidth(460);
	auto *form = new QFormLayout;
	form->addRow("From day", new QLabel(sourceDay.toString("dddd d MMMM yyyy")));
	if (range) {
		m_from = timeEdit(QTime(8, 0));
		m_to = timeEdit(QTime(12, 0));
		form->addRow("Items starting from", m_from);
		form->addRow("Up to (not including)", m_to);
	}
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
	m_summary = new QLabel;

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
	updateSummary();
}

QList<QDate> CopyDialog::targets() const
{
	QList<QDate> out;
	for (QDate d = m_first->date(); d <= m_last->date() && out.size() < 400; d = d.addDays(1))
		if (m_dow[d.dayOfWeek() - 1]->isChecked())
			out << d;
	return out;
}

void CopyDialog::updateSummary()
{
	m_summary->setText(QString("%1 day(s) will be written.").arg(targets().size()));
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

// -------------------------------------------------------------------------------------- settings

SettingsDialog::SettingsDialog(Settings &s, QWidget *parent) : QDialog(parent)
{
	setWindowTitle("EVO TV Playout settings");
	setMinimumWidth(520);
	m_filler = new QLineEdit(s.fillerPath);
	auto *browse = new QPushButton("Browse");
	connect(browse, &QPushButton::clicked, this, &SettingsDialog::browse);
	auto *fw = new QWidget;
	auto *fl = new QHBoxLayout(fw);
	fl->setContentsMargins(0, 0, 0, 0);
	fl->addWidget(m_filler, 1);
	fl->addWidget(browse);
	m_fillerTitle = new QLineEdit(s.fillerTitle);
	m_api = new QLineEdit(s.apiBase);
	m_stream = new QLineEdit(s.streamId);
	m_secret = new QLineEdit;
	m_secret->setEchoMode(QLineEdit::Password);
	m_hadSecret = !s.secretEnc.isEmpty();
	m_secret->setPlaceholderText(m_hadSecret ? "Saved. Type a new one to replace it." : "Paste the playout secret");
	m_report = new QCheckBox("Tell EVO TV what is on air (only while OBS is streaming)");
	m_report->setChecked(s.report);

	auto *form = new QFormLayout;
	form->addRow("Filler video (loops in gaps)", fw);
	form->addRow("Filler title", m_fillerTitle);
	form->addRow("EVO TV address", m_api);
	form->addRow("Stream id", m_stream);
	form->addRow("Playout secret", m_secret);
	form->addRow("", m_report);
	auto *bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
	connect(bb, &QDialogButtonBox::accepted, this, &QDialog::accept);
	connect(bb, &QDialogButtonBox::rejected, this, &QDialog::reject);
	auto *lay = new QVBoxLayout(this);
	lay->addLayout(form);
	lay->addWidget(bb);
}

void SettingsDialog::browse()
{
	const QString f = QFileDialog::getOpenFileName(this, "Choose the filler video", QString(), kMediaFilter);
	if (!f.isEmpty())
		m_filler->setText(f);
}

void SettingsDialog::apply(Settings &s) const
{
	s.fillerPath = m_filler->text().trimmed();
	s.fillerTitle = m_fillerTitle->text().trimmed();
	s.apiBase = m_api->text().trimmed();
	s.streamId = m_stream->text().trimmed();
	if (!m_secret->text().isEmpty())
		s.setSecret(m_secret->text().trimmed());
	s.report = m_report->isChecked();
}
