#include "dialogs.hpp"
#include "media-probe.hpp"

#include <QDialogButtonBox>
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

	m_day = dateEdit(rd->dayOf(item.startMs));
	m_start = timeEdit(rd->timeOf(item.startMs));
	const qint64 s = item.durationMs / 1000;
	m_length = timeEdit(QTime(int(s / 3600) % 24, int(s / 60) % 60, int(s % 60)));
	form->addRow("Day", m_day);
	form->addRow("Starts at", m_start);
	form->addRow("Length", m_length);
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
	kindChanged();
	if (m_item.durationMs <= 0 && m_kind->currentIndex() == 0)
		m_hint->setText("Length not known yet. Type it in if the file cannot be read.");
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
	MediaProbe::probe(f, this, [this](qint64 ms) {
		if (ms > 0) {
			const qint64 s = ms / 1000;
			m_length->setTime(QTime(int(s / 3600) % 24, int(s / 60) % 60, int(s % 60)));
			m_hint->setText("Length read from the file.");
		} else {
			m_hint->setText("The length could not be read. Type it in.");
		}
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
	const QTime l = m_length->time();
	it.durationMs = qint64(l.hour()) * 3600000 + qint64(l.minute()) * 60000 + qint64(l.second()) * 1000;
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
	setMinimumWidth(480);
	m_list = new QListWidget;
	m_list->addItems(initial);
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
	});

	auto *form = new QFormLayout;
	form->addRow("Start", m_mode);
	form->addRow("Time", m_time);
	auto *bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
	connect(bb, &QDialogButtonBox::accepted, this, &QDialog::accept);
	connect(bb, &QDialogButtonBox::rejected, this, &QDialog::reject);
	auto *lay = new QVBoxLayout(this);
	lay->addWidget(new QLabel("Files are added one after another, each starting when the previous one ends."));
	lay->addWidget(m_list, 1);
	lay->addWidget(pickBtn);
	lay->addLayout(form);
	lay->addWidget(bb);
}

void AddFilesDialog::pick()
{
	const QStringList f = QFileDialog::getOpenFileNames(this, "Choose video files", QString(), kMediaFilter);
	m_list->addItems(f);
}

QStringList AddFilesDialog::files() const
{
	QStringList out;
	for (int i = 0; i < m_list->count(); ++i)
		out << m_list->item(i)->text();
	return out;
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
