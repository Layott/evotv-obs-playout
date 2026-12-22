#include "playout-dock.hpp"
#include "calendar-view.hpp"
#include "clock-check.hpp"
#include "dialogs.hpp"
#include "media-probe.hpp"
#include "playout-engine.hpp"
#include "settings.hpp"
#include "updater.hpp"

#include <QApplication>
#include <QDateTime>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QEventLoop>
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QMessageBox>
#include <QMimeData>
#include <QPointer>
#include <QTimer>
#include <QVBoxLayout>
#include <obs-module.h>

enum Col { ColStart, ColEnd, ColLength, ColTitle, ColSource, ColState, ColCount };

// ------------------------------------------------------------------------------------ DropTable

static bool hasFiles(const QMimeData *m)
{
	return m && m->hasUrls();
}

void DropTable::dragEnterEvent(QDragEnterEvent *e)
{
	if (hasFiles(e->mimeData()))
		e->acceptProposedAction();
}

void DropTable::dragMoveEvent(QDragMoveEvent *e)
{
	if (hasFiles(e->mimeData()))
		e->acceptProposedAction();
}

void DropTable::dropEvent(QDropEvent *e)
{
	QStringList files;
	for (const QUrl &u : e->mimeData()->urls())
		if (u.isLocalFile() && QFileInfo(u.toLocalFile()).isFile())
			files << u.toLocalFile();
	if (!files.isEmpty()) {
		e->acceptProposedAction();
		emit filesDropped(files);
	}
}

// -------------------------------------------------------------------------------------- PlayoutDock

PlayoutDock::PlayoutDock(Rundown *rd, Settings *settings, PlayoutEngine *engine, ClockCheck *clock, PublishStatus *status, Updater *updater,
			 QWidget *parent)
	: QWidget(parent), m_rd(rd), m_settings(settings), m_engine(engine), m_status(status), m_clockCk(clock), m_updater(updater)
{
	m_day = m_today = m_rd->dayOf(QDateTime::currentMSecsSinceEpoch());
	auto *lay = new QVBoxLayout(this);

	// On-air strip
	m_onAir = new QLabel("Automation is off");
	QFont bold = m_onAir->font();
	bold.setBold(true);
	m_onAir->setFont(bold);
	m_next = new QLabel;
	m_auto = new QPushButton("Automation off");
	m_auto->setCheckable(true);
	auto *strip = new QHBoxLayout;
	auto *texts = new QVBoxLayout;
	texts->addWidget(m_onAir);
	texts->addWidget(m_next);
	strip->addLayout(texts, 1);
	strip->addWidget(m_auto);
	lay->addLayout(strip);

	// PC clock warning (only shown when the PC is more than 2 s off internet time)
	m_clockWarn = new QLabel;
	m_clockWarn->setWordWrap(true);
	{
		QPalette pal = m_clockWarn->palette();
		pal.setColor(QPalette::WindowText, QColor(230, 140, 40));
		m_clockWarn->setPalette(pal);
		QFont wf = m_clockWarn->font();
		wf.setBold(true);
		m_clockWarn->setFont(wf);
	}
	m_clockWarn->hide();
	lay->addWidget(m_clockWarn);

	// A newer release: "Update x.y.z available" and the Install update button (inbox 16). Never installs by itself.
	{
		auto *row = new QHBoxLayout;
		m_updateText = new QLabel;
		m_updateText->setWordWrap(true);
		m_updateText->setTextFormat(Qt::PlainText);
		m_updateBtn = new QPushButton("Install update");
		row->addWidget(m_updateText, 1);
		row->addWidget(m_updateBtn);
		lay->addLayout(row);
		m_updateText->hide();
		m_updateBtn->hide();
	}

	// Publishing: one line per destination (schedule and now airing), and the XMLTV file
	m_publish = new QLabel;
	m_publish->setWordWrap(true);
	m_publish->setTextFormat(Qt::PlainText);
	m_publish->hide();
	lay->addWidget(m_publish);

	// Tabs: the day list, the week and the month
	m_tabs = new QTabWidget;
	m_tabs->setDocumentMode(true);
	auto *dayPage = new QWidget;
	auto *dlay = new QVBoxLayout(dayPage);
	dlay->setContentsMargins(0, 4, 0, 0);

	// Day bar
	auto *dayBar = new QHBoxLayout;
	auto *prev = new QPushButton("Previous day");
	auto *next = new QPushButton("Next day");
	auto *today = new QPushButton("Today");
	m_dateEdit = new QDateEdit(m_day);
	m_dateEdit->setCalendarPopup(true);
	m_dateEdit->setDisplayFormat("dddd d MMMM yyyy");
	dayBar->addWidget(prev);
	dayBar->addWidget(m_dateEdit, 1);
	dayBar->addWidget(next);
	dayBar->addWidget(today);
	dlay->addLayout(dayBar);
	m_zone = new QLabel("Times in " + m_rd->zone().displayName(QDateTime::currentDateTime(), QTimeZone::LongName));
	dlay->addWidget(m_zone);

	// Table
	m_table = new DropTable(0, ColCount);
	m_table->setHorizontalHeaderLabels({"Start", "End", "Length", "Title", "Source", "State"});
	m_table->setShowGrid(false);
	m_table->setAlternatingRowColors(true);
	m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
	m_table->setSelectionMode(QAbstractItemView::ExtendedSelection);
	m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
	m_table->verticalHeader()->hide();
	m_table->horizontalHeader()->setStretchLastSection(false);
	m_table->horizontalHeader()->setSectionResizeMode(ColTitle, QHeaderView::Stretch);
	m_table->horizontalHeader()->setSectionResizeMode(ColSource, QHeaderView::ResizeToContents);
	m_table->horizontalHeader()->setSectionResizeMode(ColState, QHeaderView::ResizeToContents);
	m_table->horizontalHeader()->setSectionResizeMode(ColStart, QHeaderView::ResizeToContents);
	m_table->horizontalHeader()->setSectionResizeMode(ColEnd, QHeaderView::ResizeToContents);
	m_table->horizontalHeader()->setSectionResizeMode(ColLength, QHeaderView::ResizeToContents);
	m_table->setAcceptDrops(true);
	m_table->viewport()->setAcceptDrops(true);
	m_table->setDragDropMode(QAbstractItemView::DropOnly);
	dlay->addWidget(m_table, 1);
	m_hint = new QLabel("Drag video files from Explorer onto the table to add them.");
	dlay->addWidget(m_hint);
	m_week = new CalendarView(m_rd, m_settings, CalendarGrid::Mode::Week);
	m_month = new CalendarView(m_rd, m_settings, CalendarGrid::Mode::Month);
	m_tabs->addTab(dayPage, "Day list");
	m_tabs->addTab(m_week, "Week");
	m_tabs->addTab(m_month, "Month");
	lay->addWidget(m_tabs, 1);

	// Actions
	auto *grid = new QGridLayout;
	struct Btn {
		const char *text;
		void (PlayoutDock::*slot)();
	};
	const Btn btns[] = {{"Add files", &PlayoutDock::addFilesDialog}, {"Add live block", &PlayoutDock::addLive},
			    {"Edit", &PlayoutDock::editSelected},          {"Delete", &PlayoutDock::deleteSelected},
			    {"Chain times from here", &PlayoutDock::chain}, {"Copy day", &PlayoutDock::copyDay},
			    {"Copy time range", &PlayoutDock::copyRange},  {"Copy week", &PlayoutDock::copyWeek},
			    {"Copy month", &PlayoutDock::copyMonth},        {"Clear day", &PlayoutDock::clearDay},
			    {"Settings", &PlayoutDock::openSettings}};
	int i = 0;
	for (const Btn &b : btns) {
		auto *p = new QPushButton(b.text);
		connect(p, &QPushButton::clicked, this, b.slot);
		grid->addWidget(p, i / 3, i % 3);
		++i;
	}
	lay->addLayout(grid);

	connect(m_auto, &QPushButton::toggled, this, [this](bool on) {
		m_engine->setAutomation(on);
		if (m_engine->automationOn() != on) { // could not start
			QSignalBlocker b(m_auto);
			m_auto->setChecked(m_engine->automationOn());
		}
	});
	connect(m_engine, &PlayoutEngine::automationChanged, this, [this](bool on) {
		QSignalBlocker b(m_auto);
		m_auto->setChecked(on);
		m_auto->setText(on ? "Automation on" : "Automation off");
	});
	connect(m_engine, &PlayoutEngine::stateChanged, this, &PlayoutDock::refreshStates);
	connect(prev, &QPushButton::clicked, this, [this]() { setDay(m_day.addDays(-1)); });
	connect(next, &QPushButton::clicked, this, [this]() { setDay(m_day.addDays(1)); });
	connect(today, &QPushButton::clicked, this, [this]() { setDay(m_rd->dayOf(QDateTime::currentMSecsSinceEpoch())); });
	connect(m_dateEdit, &QDateEdit::dateChanged, this, [this](const QDate &d) {
		if (d != m_day)
			setDay(d);
	});
	connect(m_table, &QTableWidget::cellDoubleClicked, this, [this]() { editSelected(); });
	connect(m_table, &DropTable::filesDropped, this, [this](const QStringList &files) {
		addFiles(files);
	});
	connect(m_rd, &Rundown::changed, this, &PlayoutDock::rebuild);
	for (CalendarView *v : {m_week, m_month}) {
		connect(v, &CalendarView::dayChosen, this, [this](const QDate &d) {
			setDay(d);
			m_tabs->setCurrentIndex(0); // open the day in the day list
		});
		connect(v, &CalendarView::gapMinutesChanged, this, [this, v]() {
			for (CalendarView *o : {m_week, m_month})
				if (o != v)
					o->syncGapFromSettings();
			v->refresh();
			emit gapMinutesChanged();
		});
	}
	connect(m_clockCk, &ClockCheck::updated, this, &PlayoutDock::refreshClock);
	refreshClock();
	connect(m_status, &PublishStatus::changed, this, &PlayoutDock::refreshPublish);
	refreshPublish();
	connect(m_updater, &Updater::changed, this, &PlayoutDock::refreshUpdate);
	connect(m_updateBtn, &QPushButton::clicked, this, [this]() { m_updater->install(this); });
	refreshUpdate();

	m_clock.setInterval(1000);
	connect(&m_clock, &QTimer::timeout, this, &PlayoutDock::refreshStates);
	m_clock.start();

	{
		QSignalBlocker b(m_auto);
		m_auto->setChecked(m_engine->automationOn());
		m_auto->setText(m_engine->automationOn() ? "Automation on" : "Automation off");
	}
	rebuild();
}

void PlayoutDock::setDay(const QDate &d)
{
	m_day = d;
	QSignalBlocker b(m_dateEdit);
	m_dateEdit->setDate(d);
	m_week->setSelectedDay(d);
	m_month->setSelectedDay(d);
	rebuild();
}

// One block of plain text: for each destination "Name: schedule ... ; now airing ...". Errors are orange.
void PlayoutDock::refreshPublish()
{
	QStringList lines;
	bool bad = false;
	for (const Destination &d : m_settings->destinations) {
		if (!d.enabled)
			continue;
		const PublishStatus::Line l = m_status->line(d.id);
		QStringList parts;
		const bool oneWay = d.sendSchedule && !d.legacy && !d.twoWaySync;
		if (d.twoWaySync && !d.legacy)
			parts << "Two-way sync: " + (l.sync.isEmpty() ? QString("starting") : l.sync);
		if (oneWay)
			parts << "Schedule: " + (l.schedule.isEmpty() ? QString("waiting") : l.schedule);
		if ((d.shareLibrary || d.twoWaySync) && !d.legacy)
			parts << "Media list: " + (l.library.isEmpty() ? QString("waiting") : l.library);
		if (d.sendNowAiring)
			parts << "Now airing: " + (l.now.isEmpty() ? QString("sends while streaming") : l.now);
		if (parts.isEmpty())
			continue;
		bad = bad || (!l.scheduleOk && !l.schedule.isEmpty() && oneWay) || (!l.nowOk && !l.now.isEmpty() && d.sendNowAiring) ||
		      (!l.syncOk && !l.sync.isEmpty() && d.twoWaySync) || (!l.libraryOk && !l.library.isEmpty() && (d.shareLibrary || d.twoWaySync));
		lines << d.name + ": " + parts.join("   ");
	}
	if (m_settings->xmltvOn) {
		const PublishStatus::Line x = m_status->line("xmltv");
		lines << (x.schedule.isEmpty() ? QString("XMLTV file: waiting") : x.schedule);
		bad = bad || (!x.scheduleOk && !x.schedule.isEmpty());
	}
	m_publish->setVisible(!lines.isEmpty());
	m_publish->setText(lines.join(QChar(10)));
	QPalette pal = m_publish->palette();
	pal.setColor(QPalette::WindowText, bad ? QColor(230, 140, 40) : pal.color(QPalette::PlaceholderText));
	m_publish->setPalette(pal);
}

void PlayoutDock::refreshUpdate()
{
	const QString t = m_updater->text();
	m_updateText->setText(t);
	m_updateText->setVisible(!t.isEmpty());
	// OBS 33's theme stylesheet wins over a label's palette, so the warning colour goes in as a colour-only style
	m_updateText->setStyleSheet(m_updater->warn() ? QString("color: rgb(230, 140, 40);") : QString());
	m_updateBtn->setVisible(m_updater->buttonShown());
	m_updateBtn->setEnabled(m_updater->buttonEnabled());
}

void PlayoutDock::refreshClock()
{
	if (m_clockCk->tooFar()) {
		m_clockWarn->setText(ClockCheck::message(m_clockCk->offsetMs()));
		m_clockWarn->show();
	} else {
		m_clockWarn->hide();
	}
}

bool PlayoutDock::fileExists(const QString &path)
{
	auto it = m_exists.find(path);
	if (it == m_exists.end())
		it = m_exists.insert(path, QFileInfo::exists(path));
	return it.value();
}

QString PlayoutDock::selectedId() const
{
	const auto rows = m_table->selectionModel()->selectedRows();
	if (rows.isEmpty())
		return QString();
	return m_table->item(rows.first().row(), ColStart)->data(Qt::UserRole).toString();
}

QStringList PlayoutDock::selectedIds() const
{
	QStringList out;
	for (const QModelIndex &i : m_table->selectionModel()->selectedRows())
		out << m_table->item(i.row(), ColStart)->data(Qt::UserRole).toString();
	return out;
}

void PlayoutDock::rebuild()
{
	if (m_building)
		return;
	m_building = true;
	const QStringList keep = selectedIds();
	m_exists.clear();
	const QList<Item> items = m_rd->dayView(m_day, QDateTime::currentMSecsSinceEpoch());
	m_table->setRowCount(items.size());
	for (int r = 0; r < items.size(); ++r) {
		const Item &it = items[r];
		auto cell = [&](int c, const QString &text) {
			auto *w = new QTableWidgetItem(text);
			w->setFlags(w->flags() & ~Qt::ItemIsEditable);
			m_table->setItem(r, c, w);
			return w;
		};
		cell(ColStart, m_rd->timeOf(it.startMs).toString("HH:mm:ss"))->setData(Qt::UserRole, it.id);
		cell(ColEnd, it.durationMs > 0 ? m_rd->timeOf(it.airEndMs()).toString("HH:mm:ss") : "?");
		cell(ColLength, formatLength(it.durationMs > 0 ? it.airEndMs() - it.startMs : 0));
		cell(ColTitle, it.title);
		QString src = it.kind == Item::File ? QFileInfo(it.path).fileName() : "Live: " + it.scene;
		if (it.kind == Item::File && it.path.isEmpty() && !it.fileId.isEmpty())
			src = "Website file, not found on this PC";
		if (it.kind == Item::File && (it.inPointMs > 0 || it.outPointMs > 0))
			src += "  [" + (it.inPointMs > 0 ? formatLength(it.inPointMs) : QString("0:00:00")) + " to " +
			       (it.outPointMs > 0 ? formatLength(it.outPointMs) : QString("end")) + "]";
		cell(ColSource, src);
		cell(ColState, QString());
	}
	m_table->clearSelection();
	for (int r = 0; r < items.size(); ++r)
		if (keep.contains(items[r].id))
			m_table->selectRow(r);
	m_building = false;
	refreshStates();
}

void PlayoutDock::refreshStates()
{
	if (m_building)
		return;
	const qint64 now = QDateTime::currentMSecsSinceEpoch();
	if (const QDate today = m_rd->dayOf(now); today != m_today) {
		const QDate shown = Rundown::followDay(m_day, m_today, today);
		m_today = today;
		if (shown != m_day) {
			setDay(shown); // rebuilds, which comes back here
			return;
		}
	}
	if (++m_tickCount % 5 == 0)
		m_exists.clear();
	const QSet<QString> overlaps = m_rd->overlappingIds();
	const QStringList scenes = liveSceneNames();
	const auto nextItem = m_rd->nextAfter(now);
	const QString onAirId = m_engine->automationOn() ? m_engine->currentItemId() : QString();

	for (int r = 0; r < m_table->rowCount(); ++r) {
		auto *startCell = m_table->item(r, ColStart);
		if (!startCell)
			continue;
		const QString id = startCell->data(Qt::UserRole).toString();
		const auto it = m_rd->find(id);
		if (!it)
			continue;
		QStringList states;
		QColor color;
		const bool problem[3] = {it->kind == Item::File && !fileExists(it->path), overlaps.contains(id),
					 it->durationMs <= 0};
		const bool noScene = it->kind == Item::Live && !scenes.contains(it->scene);
		const bool cannotOpen = id == onAirId && m_engine->stalled();
		if (cannotOpen) {
			states << "Cannot open the file, trying again";
			color = QColor(230, 140, 40);
		} else if (id == onAirId && m_engine->mode() != PlayoutEngine::Mode::Filler) {
			states << "On air";
			color = QColor(60, 170, 90);
		} else if (it->durationMs > 0 && it->airEndMs() <= now) {
			states << "Aired";
		} else if (nextItem && nextItem->id == id) {
			states << "Next";
		}
		if (m_status->fromWebsite(id, now))
			states << "From website";
		if (problem[0])
			states << "File missing";
		if (noScene)
			states << "Scene missing";
		if (problem[1])
			states << "Overlaps";
		if (problem[2])
			states << "Set length";
		if (problem[0] || problem[1] || problem[2] || noScene || cannotOpen)
			color = QColor(230, 140, 40);
		else if (!color.isValid() && m_status->fromWebsite(id, now))
			color = QColor(70, 140, 220);
		auto *stateCell = m_table->item(r, ColState);
		if (stateCell) {
			stateCell->setText(states.join(", "));
			stateCell->setForeground(color.isValid() ? QBrush(color) : QBrush());
		}
		QFont f = startCell->font();
		const bool air = (id == onAirId);
		if (f.bold() != air) {
			f.setBold(air);
			for (int c = 0; c < ColCount; ++c)
				if (auto *w = m_table->item(r, c))
					w->setFont(f);
		}
	}

	// On-air strip
	QString air = "Automation is off";
	if (m_engine->automationOn()) {
		const auto mode = m_engine->mode();
		if (mode == PlayoutEngine::Mode::Filler) {
			air = "ON AIR: Filler (" + m_settings->fillerTitle + ")";
		} else if (const auto it = m_rd->find(m_engine->currentItemId())) {
			const qint64 left = std::max<qint64>(0, it->airEndMs() - now);
			air = QString("ON AIR: %1   %2 to %3   %4 left")
				      .arg(it->title, m_rd->timeOf(it->startMs).toString("HH:mm:ss"),
					   m_rd->timeOf(it->airEndMs()).toString("HH:mm:ss"), formatLength(left));
		} else {
			air = "ON AIR: nothing";
		}
	}
	m_onAir->setText(air);
	m_next->setText(nextItem ? QString("NEXT: %1 at %2").arg(nextItem->title,
								m_rd->dayOf(nextItem->startMs) == m_rd->dayOf(now)
									? m_rd->timeOf(nextItem->startMs).toString("HH:mm:ss")
									: m_rd->dayOf(nextItem->startMs).toString("ddd d MMM") + " " +
										  m_rd->timeOf(nextItem->startMs).toString("HH:mm"))
				 : "NEXT: nothing scheduled");
	m_auto->setText(m_engine->automationOn() ? "Automation on" : "Automation off");
}

void PlayoutDock::editSelected()
{
	const auto it = m_rd->find(selectedId());
	if (!it)
		return;
	ItemDialog dlg(m_rd, *it, false, this);
	if (dlg.exec() == QDialog::Accepted)
		m_rd->update(dlg.result());
}

void PlayoutDock::addLive()
{
	Item it;
	it.kind = Item::Live;
	const auto cur = m_rd->find(selectedId());
	qint64 start = m_rd->toMs(m_day, QTime(12, 0));
	if (cur && cur->durationMs > 0)
		start = cur->endMs();
	it.startMs = start;
	it.durationMs = 60 * 60 * 1000;
	it.title = "Live";
	ItemDialog dlg(m_rd, it, true, this);
	if (dlg.exec() == QDialog::Accepted)
		m_rd->add(dlg.result());
}

void PlayoutDock::addFilesDialog()
{
	addFiles({});
}

// Open the Add files dialog (with `initial` already listed). It probes the lengths and shows when each
// file will air; on OK the files are added back to back from the chosen start.
void PlayoutDock::addFiles(const QStringList &initial)
{
	std::optional<qint64> sel, last;
	if (const auto cur = m_rd->find(selectedId()))
		if (cur->durationMs > 0)
			sel = cur->endMs();
	const QList<Item> day = m_rd->itemsOnDay(m_day);
	if (!day.isEmpty()) {
		qint64 e = 0;
		for (const Item &i : day)
			e = std::max(e, i.endMs());
		last = e;
	}
	AddFilesDialog dlg(m_rd, m_day, sel, last, initial, this);
	if (dlg.exec() != QDialog::Accepted)
		return;
	const QList<FileEntry> entries = dlg.entries();
	if (entries.isEmpty())
		return;
	const qint64 startMs = dlg.startMs();
	qint64 cursor = startMs;
	int unreadable = 0;
	for (const FileEntry &fe : entries) {
		Item it;
		it.kind = Item::File;
		it.path = fe.path;
		it.title = QFileInfo(fe.path).completeBaseName().replace('_', ' ');
		it.startMs = cursor;
		it.fileLengthMs = std::max<qint64>(0, fe.fileLengthMs);
		it.inPointMs = fe.inMs;
		it.outPointMs = (it.fileLengthMs > 0 && fe.outMs >= it.fileLengthMs) ? 0 : fe.outMs;
		if (it.outPointMs > 0 && it.outPointMs <= it.inPointMs)
			it.outPointMs = 0;
		it.durationMs = it.playLenMs();
		if (it.durationMs <= 0)
			++unreadable;
		m_rd->add(it);
		cursor += it.durationMs;
	}
	if (unreadable)
		QMessageBox::information(this, "EVO TV Playout",
					 QString("%1 file(s) have no length yet (the state says \"Set length\"). "
						 "Edit them and type the length in.")
						 .arg(unreadable));
	setDay(m_rd->dayOf(startMs));
}

void PlayoutDock::deleteSelected()
{
	const QStringList ids = selectedIds();
	if (ids.isEmpty())
		return;
	if (ids.size() > 1 &&
	    QMessageBox::question(this, "Delete", QString("Delete %1 items?").arg(ids.size())) != QMessageBox::Yes)
		return;
	for (const QString &id : ids)
		m_rd->remove(id);
}

void PlayoutDock::chain()
{
	const QString id = selectedId();
	if (id.isEmpty()) {
		QMessageBox::information(this, "EVO TV Playout",
					 "Select a row first. The items after it will start one after another.");
		return;
	}
	m_rd->chainFrom(id);
}

// A copy that removes anything, or writes a lot, is counted first (nothing changed yet) and the operator
// confirms the numbers. Small Add copies go straight through.
static bool confirmCopy(QWidget *parent, const QString &title, const CopyPreview &pv, int targetUnits, const QString &unit)
{
	if (pv.removeItems == 0 && pv.writeItems < 100)
		return true;
	QString msg = QString("This writes %1 item(s) on %2 day(s), over %3 %4.").arg(pv.writeItems).arg(pv.writeDays).arg(targetUnits).arg(unit);
	if (pv.removeItems > 0)
		msg += QString("\n\nReplace removes %1 item(s) that are in those days now.").arg(pv.removeItems);
	msg += "\n\nThere is no undo. Continue?";
	return QMessageBox::question(parent, title, msg) == QMessageBox::Yes;
}

void PlayoutDock::copyDay()
{
	const QDate day = m_day; // the list may move on at midnight while the box is open
	CopyDialog dlg(m_rd, day, false, this);
	if (dlg.exec() != QDialog::Accepted)
		return;
	const QList<QDate> t = dlg.targets();
	if (t.isEmpty())
		return;
	CopyPreview pv;
	m_rd->copyDay(day, t, dlg.mode(), &pv);
	if (!confirmCopy(this, "Copy day", pv, int(t.size()), "day(s)"))
		return;
	m_rd->copyDay(day, t, dlg.mode());
}

void PlayoutDock::copyRange()
{
	const QDate day = m_day;
	CopyDialog dlg(m_rd, day, true, this);
	if (dlg.exec() != QDialog::Accepted)
		return;
	const QList<QDate> t = dlg.targets();
	if (t.isEmpty())
		return;
	CopyPreview pv;
	m_rd->copyRange(day, dlg.from(), dlg.to(), t, dlg.targetStart(), dlg.mode(), &pv);
	if (!confirmCopy(this, "Copy time range", pv, int(t.size()), "day(s)"))
		return;
	m_rd->copyRange(day, dlg.from(), dlg.to(), t, dlg.targetStart(), dlg.mode());
}

void PlayoutDock::copyWeek()
{
	CopyWeekDialog dlg(m_rd, m_day, this);
	if (dlg.exec() != QDialog::Accepted)
		return;
	const QList<QDate> t = dlg.targets();
	if (t.isEmpty())
		return;
	CopyPreview pv;
	m_rd->copyWeek(dlg.blockStart(), t, dlg.mode(), &pv);
	if (!confirmCopy(this, "Copy week", pv, int(t.size()), "week(s)"))
		return;
	const int n = m_rd->copyWeek(dlg.blockStart(), t, dlg.mode());
	QMessageBox::information(this, "Copy week", QString("Copied %1 item(s) onto %2 week(s).").arg(n).arg(t.size()));
}

void PlayoutDock::copyMonth()
{
	CopyMonthDialog dlg(m_rd, m_day, this);
	if (dlg.exec() != QDialog::Accepted)
		return;
	const QList<QDate> t = dlg.targets();
	if (t.isEmpty())
		return;
	CopyPreview pv;
	m_rd->copyMonth(dlg.sourceMonth(), t, dlg.align(), dlg.mode(), &pv);
	if (!confirmCopy(this, "Copy month", pv, int(t.size()), "month(s)"))
		return;
	const CopyReport rep = m_rd->copyMonth(dlg.sourceMonth(), t, dlg.align(), dlg.mode());
	QMessageBox::information(this, "Copy month", monthCopyReport(rep, t.size()));
}

void PlayoutDock::clearDay()
{
	const QDate day = m_day;
	const int n = m_rd->itemsOnDay(day).size();
	if (n == 0)
		return;
	if (QMessageBox::question(this, "Clear day",
				  QString("Remove all %1 item(s) on %2?").arg(n).arg(day.toString("dddd d MMMM"))) ==
	    QMessageBox::Yes)
		m_rd->clearDay(day);
}

void PlayoutDock::openSettings()
{
	SettingsDialog dlg(*m_settings, this);
	if (dlg.exec() == QDialog::Accepted) {
		dlg.apply(*m_settings);
		refreshPublish();
		emit settingsChanged();
	}
}
