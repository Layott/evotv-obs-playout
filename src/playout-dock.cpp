#include "playout-dock.hpp"
#include "dialogs.hpp"
#include "media-probe.hpp"
#include "playout-engine.hpp"
#include "settings.hpp"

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

PlayoutDock::PlayoutDock(Rundown *rd, Settings *settings, PlayoutEngine *engine, QWidget *parent)
	: QWidget(parent), m_rd(rd), m_settings(settings), m_engine(engine)
{
	m_day = m_rd->dayOf(QDateTime::currentMSecsSinceEpoch());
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
	lay->addLayout(dayBar);
	m_zone = new QLabel("Times in " + m_rd->zone().displayName(QDateTime::currentDateTime(), QTimeZone::LongName));
	lay->addWidget(m_zone);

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
	lay->addWidget(m_table, 1);
	m_hint = new QLabel("Drag video files from Explorer onto the table to add them.");
	lay->addWidget(m_hint);

	// Actions
	auto *grid = new QGridLayout;
	struct Btn {
		const char *text;
		void (PlayoutDock::*slot)();
	};
	const Btn btns[] = {{"Add files", &PlayoutDock::addFilesDialog}, {"Add live block", &PlayoutDock::addLive},
			    {"Edit", &PlayoutDock::editSelected},          {"Delete", &PlayoutDock::deleteSelected},
			    {"Chain times from here", &PlayoutDock::chain}, {"Copy day", &PlayoutDock::copyDay},
			    {"Copy time range", &PlayoutDock::copyRange},  {"Clear day", &PlayoutDock::clearDay},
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
		QStringList f = files;
		addFiles(f, 0);
	});
	connect(m_rd, &Rundown::changed, this, &PlayoutDock::rebuild);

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
	rebuild();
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
	const QList<Item> items = m_rd->itemsOnDay(m_day);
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
		cell(ColEnd, it.durationMs > 0 ? m_rd->timeOf(it.endMs()).toString("HH:mm:ss") : "?");
		cell(ColLength, formatLength(it.durationMs));
		cell(ColTitle, it.title);
		cell(ColSource, it.kind == Item::File ? QFileInfo(it.path).fileName() : "Live: " + it.scene);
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
	if (++m_tickCount % 5 == 0)
		m_exists.clear();
	const QSet<QString> overlaps = m_rd->overlappingIds();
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
		if (id == onAirId && m_engine->mode() != PlayoutEngine::Mode::Filler) {
			states << "On air";
			color = QColor(60, 170, 90);
		} else if (it->durationMs > 0 && it->endMs() <= now) {
			states << "Aired";
		} else if (nextItem && nextItem->id == id) {
			states << "Next";
		}
		if (problem[0])
			states << "File missing";
		if (problem[1])
			states << "Overlaps";
		if (problem[2])
			states << "Set length";
		if (problem[0] || problem[1] || problem[2])
			color = QColor(230, 140, 40);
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
			const qint64 left = std::max<qint64>(0, it->endMs() - now);
			air = QString("ON AIR: %1   %2 to %3   %4 left")
				      .arg(it->title, m_rd->timeOf(it->startMs).toString("HH:mm:ss"),
					   m_rd->timeOf(it->endMs()).toString("HH:mm:ss"), formatLength(left));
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
	AddFilesDialog dlg(m_rd, m_day, sel, last, {}, this);
	if (dlg.exec() == QDialog::Accepted)
		addFiles(dlg.files(), dlg.startMs());
}

// Probe every file's length, then add them back to back from startMs (0 means ask).
void PlayoutDock::addFiles(const QStringList &files, qint64 startMs)
{
	if (files.isEmpty())
		return;
	if (startMs == 0) {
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
		AddFilesDialog dlg(m_rd, m_day, sel, last, files, this);
		if (dlg.exec() != QDialog::Accepted)
			return;
		addFiles(dlg.files(), dlg.startMs());
		return;
	}
	auto durations = std::make_shared<QVector<qint64>>(files.size(), -1);
	auto pending = std::make_shared<int>(files.size());
	QEventLoop loop;
	QApplication::setOverrideCursor(Qt::WaitCursor);
	for (int i = 0; i < files.size(); ++i) {
		QPointer<QEventLoop> lp(&loop);
		MediaProbe::probe(files[i], this, [=](qint64 ms) {
			(*durations)[i] = ms;
			if (--*pending == 0 && lp)
				lp->quit();
		});
	}
	// A file the system cannot open must not freeze the dock: give up after 20 s and say "Set length".
	QTimer::singleShot(20000, &loop, &QEventLoop::quit);
	if (*pending > 0)
		loop.exec();
	QApplication::restoreOverrideCursor();
	qint64 cursor = startMs;
	int unreadable = 0;
	for (int i = 0; i < files.size(); ++i) {
		Item it;
		it.kind = Item::File;
		it.path = files[i];
		it.title = QFileInfo(files[i]).completeBaseName().replace('_', ' ');
		it.startMs = cursor;
		it.durationMs = std::max<qint64>(0, (*durations)[i]);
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

void PlayoutDock::copyDay()
{
	CopyDialog dlg(m_rd, m_day, false, this);
	if (dlg.exec() != QDialog::Accepted)
		return;
	const QList<QDate> t = dlg.targets();
	if (t.isEmpty())
		return;
	m_rd->copyDay(m_day, t, dlg.mode());
}

void PlayoutDock::copyRange()
{
	CopyDialog dlg(m_rd, m_day, true, this);
	if (dlg.exec() != QDialog::Accepted)
		return;
	const QList<QDate> t = dlg.targets();
	if (t.isEmpty())
		return;
	m_rd->copyRange(m_day, dlg.from(), dlg.to(), t, dlg.targetStart(), dlg.mode());
}

void PlayoutDock::clearDay()
{
	const int n = m_rd->itemsOnDay(m_day).size();
	if (n == 0)
		return;
	if (QMessageBox::question(this, "Clear day",
				  QString("Remove all %1 item(s) on %2?").arg(n).arg(m_day.toString("dddd d MMMM"))) ==
	    QMessageBox::Yes)
		m_rd->clearDay(m_day);
}

void PlayoutDock::openSettings()
{
	SettingsDialog dlg(*m_settings, this);
	if (dlg.exec() == QDialog::Accepted) {
		dlg.apply(*m_settings);
		emit settingsChanged();
	}
}
