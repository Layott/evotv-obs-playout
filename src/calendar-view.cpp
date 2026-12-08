#include "calendar-view.hpp"
#include "settings.hpp"

#include <QDateTime>
#include <QFileInfo>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QHelpEvent>
#include <QLabel>
#include <QLocale>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QPushButton>
#include <QRegularExpression>
#include <QToolTip>
#include <QVBoxLayout>

static QColor blend(const QColor &a, const QColor &b, double t)
{
	return QColor::fromRgbF(a.redF() * (1 - t) + b.redF() * t, a.greenF() * (1 - t) + b.greenF() * t,
				a.blueF() * (1 - t) + b.blueF() * t);
}
static const QColor kWarn(230, 140, 40);
static const QColor kBad(225, 85, 75);

static QString hm(const Rundown *rd, qint64 ms)
{
	return rd->timeOf(ms).toString("HH:mm");
}
static QString span(qint64 ms)
{
	const qint64 m = (ms + 30000) / 60000;
	return m >= 60 ? QString("%1h%2").arg(m / 60).arg(m % 60, 2, 10, QChar('0')) : QString("%1 min").arg(m);
}

// ------------------------------------------------------------------------------------ grid widget

CalendarGrid::CalendarGrid(Rundown *rd, Mode mode, QWidget *parent) : QWidget(parent), m_rd(rd), m_mode(mode)
{
	setMouseTracking(true);
	setMinimumHeight(mode == Mode::Month ? 240 : 260);
	setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

void CalendarGrid::setCells(const QList<CalendarCell> &cells, int columns)
{
	m_cells = cells;
	m_cols = columns;
	update();
}

int CalendarGrid::headerHeight() const
{
	if (m_cols != 7)
		return 0; // the week is one row per day, no weekday names
	return fontMetrics().height() + 8;
}

QRect CalendarGrid::cellRect(int index) const
{
	const int rows = std::max(1, (int(m_cells.size()) + m_cols - 1) / m_cols);
	const int gap = 3; // spacing between cells: the only separation, no lines
	const int top = headerHeight();
	const double cw = double(width()) / m_cols;
	const double ch = double(height() - top) / rows;
	const int r = index / m_cols, c = index % m_cols;
	return QRect(int(c * cw) + gap / 2, top + int(r * ch) + gap / 2, int(cw) - gap, int(ch) - gap);
}

int CalendarGrid::cellAt(const QPoint &p) const
{
	for (int i = 0; i < m_cells.size(); ++i)
		if (cellRect(i).contains(p))
			return i;
	return -1;
}

QString CalendarGrid::tooltipFor(const CalendarCell &c) const
{
	QStringList l;
	l << c.date.toString("dddd d MMMM yyyy");
	if (c.sum.count == 0) {
		l << "Nothing scheduled";
		return l.join("\n");
	}
	l << QString("%1 item(s), first start %2, last end %3").arg(c.sum.count).arg(hm(m_rd, c.sum.firstStartMs), hm(m_rd, c.sum.lastEndMs));
	if (c.sum.gapCount)
		l << QString("%1 gap(s), longest %2").arg(c.sum.gapCount).arg(span(c.sum.longestGapMs));
	if (c.sum.overlaps)
		l << "Items overlap";
	if (c.missingFiles)
		l << QString("%1 file(s) missing").arg(c.missingFiles);
	if (c.sum.unsetLength)
		l << QString("%1 item(s) with no length").arg(c.sum.unsetLength);
	for (const QString &it : c.itemLines)
		l << it;
	l << "Click to open this day";
	return l.join("\n");
}

bool CalendarGrid::event(QEvent *e)
{
	if (e->type() == QEvent::ToolTip) {
		auto *he = static_cast<QHelpEvent *>(e);
		const int i = cellAt(he->pos());
		if (i >= 0)
			QToolTip::showText(he->globalPos(), tooltipFor(m_cells[i]), this);
		else
			QToolTip::hideText();
		return true;
	}
	return QWidget::event(e);
}

void CalendarGrid::mousePressEvent(QMouseEvent *e)
{
	if (e->button() != Qt::LeftButton)
		return;
	const int i = cellAt(e->pos());
	if (i >= 0)
		emit dayClicked(m_cells[i].date);
}

void CalendarGrid::mouseMoveEvent(QMouseEvent *e)
{
	const int i = cellAt(e->pos());
	if (i != m_hover) {
		m_hover = i;
		update();
	}
}

void CalendarGrid::leaveEvent(QEvent *)
{
	m_hover = -1;
	update();
}

void CalendarGrid::paintEvent(QPaintEvent *)
{
	QPainter p(this);
	p.setRenderHint(QPainter::Antialiasing);
	const QPalette pal = palette();
	const QColor window = pal.color(QPalette::Window), base = pal.color(QPalette::Base), text = pal.color(QPalette::WindowText);
	const QColor hi = pal.color(QPalette::Highlight), hiText = pal.color(QPalette::HighlightedText);
	const QColor muted = blend(window, text, 0.55);
	p.fillRect(rect(), window);

	// Weekday names (Monday first)
	QFont small = font();
	small.setPointSizeF(std::max(7.0, font().pointSizeF() - 1.0));
	p.setFont(small);
	p.setPen(muted);
	const double cw = double(width()) / m_cols;
	if (m_cols == 7)
		for (int c = 0; c < 7; ++c)
			p.drawText(QRectF(c * cw, 0, cw, headerHeight()), Qt::AlignCenter, QLocale().dayName(c + 1, QLocale::ShortFormat));

	const bool month = (m_mode == Mode::Month);
	for (int i = 0; i < m_cells.size(); ++i) {
		const CalendarCell &c = m_cells[i];
		const QRect r = cellRect(i);
		const bool today = (c.date == m_today), sel = (c.date == m_selected);
		QColor fill = c.inRange ? blend(window, base, 0.85) : blend(window, base, 0.25);
		if (c.sum.count == 0 && c.inRange)
			fill = blend(window, base, 0.55);
		if (sel)
			fill = blend(fill, hi, 0.30);
		if (i == m_hover)
			fill = blend(fill, text, 0.10);
		QColor fg = c.inRange ? text : muted;
		QColor sub = c.inRange ? muted : blend(window, text, 0.35);
		if (today) { // today is a solid fill, never an outline
			fill = hi;
			fg = hiText;
			sub = blend(hi, hiText, 0.75);
		}
		p.setPen(Qt::NoPen);
		p.setBrush(fill);
		p.drawRoundedRect(r, 5, 5);

		if (!month) {
			// Week: one wide row per day. Left: the date. Right: the summary, warnings, then the items.
			const int pad = 8;
			const int leftW = 78;
			QFont big = font();
			big.setBold(true);
			big.setPointSizeF(font().pointSizeF() + 3);
			p.setFont(big);
			p.setPen(fg);
			p.drawText(QRect(r.left() + pad, r.top() + 4, leftW, QFontMetrics(big).height()), Qt::AlignLeft | Qt::AlignVCenter, QString::number(c.date.day()));
			QFont nameF = font();
			p.setFont(nameF);
			p.setPen(sub);
			p.drawText(QRect(r.left() + pad, r.top() + 4 + QFontMetrics(big).height(), leftW, QFontMetrics(nameF).height()),
				   Qt::AlignLeft | Qt::AlignVCenter, c.date.toString("ddd d MMM").section(' ', 0, 0) + " " + c.date.toString("MMM"));
			const QRect body(r.left() + pad + leftW, r.top() + 4, r.width() - leftW - 2 * pad, r.height() - 8);
			p.setClipRect(body);
			const QFontMetrics fm(nameF);
			int x = body.left(), y = body.top();
			auto seg = [&](const QString &t, const QColor &col) {
				p.setPen(col);
				p.drawText(QPoint(x, y + fm.ascent()), t);
				x += fm.horizontalAdvance(t);
			};
			if (c.sum.count == 0) {
				seg("Nothing scheduled", sub);
			} else {
				seg(QString("%1 item(s), %2-%3").arg(c.sum.count).arg(hm(m_rd, c.sum.firstStartMs), hm(m_rd, c.sum.lastEndMs)), fg);
				if (c.sum.gapCount)
					seg(QString("   %1 gap(s), longest %2").arg(c.sum.gapCount).arg(span(c.sum.longestGapMs)), today ? hiText : kWarn);
				if (c.sum.overlaps)
					seg("   overlap", today ? hiText : kWarn);
				if (c.sum.unsetLength)
					seg("   no length", today ? hiText : kWarn);
				if (c.missingFiles)
					seg(QString("   %1 file(s) missing").arg(c.missingFiles), today ? hiText : kBad);
				p.setPen(sub);
				// Only whole lines: the rectangle is a multiple of the line height, so no half cut line shows.
				const int top = y + fm.height() + 2;
				const int lines = std::max(0, (body.bottom() - top + 1) / fm.height());
				if (lines >= 1) {
					const QString all = c.itemLines.join("    ");
					QRect itemsR(body.left(), top, body.width(), lines * fm.height());
					p.setClipRect(itemsR);
					if (lines == 1)
						p.drawText(itemsR, Qt::AlignLeft | Qt::AlignVCenter, fm.elidedText(all, Qt::ElideRight, body.width()));
					else
						p.drawText(itemsR, Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, all);
				}
			}
			p.setClipping(false);
			continue;
		}

		const int pad = 5;
		QRect in = r.adjusted(pad, pad - 1, -pad, -pad + 1);
		QFont day = font();
		day.setBold(true);
		p.setFont(day);
		p.setPen(fg);
		const QString num = QString::number(c.date.day());
		const int numH = QFontMetrics(day).height();
		p.drawText(QRect(in.left(), in.top(), in.width(), numH), Qt::AlignLeft | Qt::AlignVCenter,
			   month && c.date.day() == 1 ? c.date.toString("d MMM") : num);
		if (!month)
			p.drawText(QRect(in.left(), in.top(), in.width(), numH), Qt::AlignRight | Qt::AlignVCenter, QLocale().dayName(c.date.dayOfWeek(), QLocale::ShortFormat));
		else if (c.sum.count > 0)
			p.drawText(QRect(in.left(), in.top(), in.width(), numH), Qt::AlignRight | Qt::AlignVCenter, QString::number(c.sum.count));

		p.setFont(small);
		const QFontMetrics fm(small);
		int y = in.top() + numH;
		auto line = [&](const QString &t, const QColor &col) {
			if (y + fm.height() > in.bottom() + 2)
				return false;
			p.setPen(col);
			p.drawText(QRect(in.left(), y, in.width(), fm.height()), Qt::AlignLeft | Qt::AlignVCenter,
				   fm.elidedText(t, Qt::ElideRight, in.width()));
			y += fm.height();
			return true;
		};
		if (c.sum.count == 0) {
			if (!month)
				line("Nothing scheduled", sub);
			continue;
		}
		if (month) {
			line(hm(m_rd, c.sum.firstStartMs).remove(QRegularExpression("^0")) + "-" + hm(m_rd, c.sum.lastEndMs).remove(QRegularExpression("^0")), sub);
		} else {
			line(QString("%1 item(s), %2-%3").arg(c.sum.count).arg(hm(m_rd, c.sum.firstStartMs), hm(m_rd, c.sum.lastEndMs)), sub);
		}
		// Warnings in a colour that carries meaning, never decoration
		QStringList w;
		if (c.sum.gapCount)
			w << (month ? QString("gap %1").arg(span(c.sum.longestGapMs)) : QString("%1 gap(s), longest %2").arg(c.sum.gapCount).arg(span(c.sum.longestGapMs)));
		if (c.sum.overlaps)
			w << "overlap";
		if (c.sum.unsetLength)
			w << "no length";
		bool drewWarn = true, drewBad = true;
		if (!w.isEmpty())
			drewWarn = line(w.join(", "), today ? hiText : kWarn);
		if (c.missingFiles)
			drewBad = line(QString("%1 missing").arg(c.missingFiles), today ? hiText : kBad);
		// No room for the words: a flat dot, orange for gap or overlap, red for a missing file
		// (the tooltip says which). Solid, no glow.
		if (!drewBad || !drewWarn) {
			p.setPen(Qt::NoPen);
			p.setBrush(!drewBad ? (today ? hiText : kBad) : (today ? hiText : kWarn));
			p.drawEllipse(QRect(in.right() - 6 - QFontMetrics(day).horizontalAdvance(QString::number(c.sum.count)) - 8, in.top() + numH / 2 - 3, 7, 7));
		}
		if (!month) {
			int shown = 0;
			for (const QString &l : c.itemLines) {
				if (!line(l, fg))
					break;
				++shown;
			}
			if (shown < c.itemLines.size() && y + fm.height() > in.bottom() + 2) {
				// no room for "+ more": the cell shows the count in its summary line already
			}
		}
	}
}

// ------------------------------------------------------------------------------------- the widget

CalendarView::CalendarView(Rundown *rd, Settings *settings, CalendarGrid::Mode mode, QWidget *parent)
	: QWidget(parent), m_rd(rd), m_settings(settings), m_mode(mode)
{
	const QDate today = m_rd->dayOf(QDateTime::currentMSecsSinceEpoch());
	m_anchor = today;
	m_selected = today;
	auto *lay = new QVBoxLayout(this);
	lay->setContentsMargins(0, 4, 0, 0);
	auto *bar = new QHBoxLayout;
	auto *prev = new QPushButton(mode == CalendarGrid::Mode::Month ? "Previous month" : "Previous week");
	auto *next = new QPushButton(mode == CalendarGrid::Mode::Month ? "Next month" : "Next week");
	auto *todayBtn = new QPushButton("Today");
	m_title = new QLabel;
	QFont f = m_title->font();
	f.setBold(true);
	m_title->setFont(f);
	m_title->setAlignment(Qt::AlignCenter);
	bar->addWidget(prev);
	bar->addWidget(m_title, 1);
	bar->addWidget(next);
	bar->addWidget(todayBtn);
	lay->addLayout(bar);
	m_grid = new CalendarGrid(m_rd, mode, this);
	lay->addWidget(m_grid, 1);
	auto *foot = new QHBoxLayout;
	foot->addWidget(new QLabel("Warn about gaps of at least"));
	m_gap = new QSpinBox;
	m_gap->setRange(1, 600);
	m_gap->setSuffix(" min");
	m_gap->setValue(m_settings->gapMinutes);
	foot->addWidget(m_gap);
	foot->addStretch(1);
	foot->addWidget(new QLabel("Click a day to open it in the day list"));
	lay->addLayout(foot);

	connect(prev, &QPushButton::clicked, this, [this]() { step(-1); });
	connect(next, &QPushButton::clicked, this, [this]() { step(1); });
	connect(todayBtn, &QPushButton::clicked, this, [this]() { showDay(m_rd->dayOf(QDateTime::currentMSecsSinceEpoch())); });
	connect(m_grid, &CalendarGrid::dayClicked, this, &CalendarView::dayChosen);
	connect(m_gap, qOverload<int>(&QSpinBox::valueChanged), this, [this](int v) {
		if (m_syncingGap)
			return;
		m_settings->gapMinutes = v;
		emit gapMinutesChanged();
	});
	connect(m_rd, &Rundown::changed, this, [this]() { refresh(); });
	m_timer.setInterval(5000);
	connect(&m_timer, &QTimer::timeout, this, &CalendarView::refreshFiles);
	m_timer.start();
	refresh();
}

void CalendarView::syncGapFromSettings()
{
	m_syncingGap = true;
	m_gap->setValue(m_settings->gapMinutes);
	m_syncingGap = false;
	refresh();
}

QDate CalendarView::rangeStart() const
{
	if (m_mode == CalendarGrid::Mode::Week)
		return m_anchor.addDays(-(m_anchor.dayOfWeek() - 1)); // Monday
	const QDate first(m_anchor.year(), m_anchor.month(), 1);
	return first.addDays(-(first.dayOfWeek() - 1));
}

void CalendarView::step(int dir)
{
	m_anchor = (m_mode == CalendarGrid::Mode::Week) ? m_anchor.addDays(7 * dir) : m_anchor.addMonths(dir);
	refresh();
}

void CalendarView::showDay(const QDate &d)
{
	m_anchor = d;
	refresh();
}

void CalendarView::setSelectedDay(const QDate &d)
{
	m_selected = d;
	// Keep the selected day on screen when it is changed from the day list.
	bool visible = false;
	for (const CalendarCell &c : m_cells)
		if (c.date == d && c.inRange)
			visible = true;
	if (!visible)
		m_anchor = d;
	refresh();
}

void CalendarView::refreshFiles()
{
	if (!isVisible()) // the file checks hit the disk (and maybe a network drive): only for a tab that is showing
		return;
	m_exists.clear();
	refresh();
}

void CalendarView::refresh()
{
	const QDate start = rangeStart();
	const bool month = (m_mode == CalendarGrid::Mode::Month);
	const int days = month ? 42 : 7;
	const qint64 threshold = qint64(m_settings->gapMinutes) * 60000;
	m_cells.clear();
	for (int i = 0; i < days; ++i) {
		CalendarCell c;
		c.date = start.addDays(i);
		c.inRange = !month || (c.date.month() == m_anchor.month() && c.date.year() == m_anchor.year());
		c.sum = m_rd->summarize(c.date, threshold);
		if (c.sum.count > 0) {
			for (const Item &it : m_rd->itemsOnDay(c.date)) {
				if (it.kind == Item::File) {
					auto f = m_exists.find(it.path);
					if (f == m_exists.end())
						f = m_exists.insert(it.path, QFileInfo::exists(it.path));
					if (!f.value())
						++c.missingFiles;
				}
				if (!month)
					c.itemLines << hm(m_rd, it.startMs) + " " + it.title;
			}
		}
		m_cells << c;
	}
	// Drop a trailing all-outside week so a month that fits in 5 rows does not show an empty row.
	if (month)
		while (m_cells.size() > 35 && !m_cells[m_cells.size() - 7].inRange)
			for (int k = 0; k < 7; ++k)
				m_cells.removeLast();
	if (month)
		m_title->setText(QDate(m_anchor.year(), m_anchor.month(), 1).toString("MMMM yyyy"));
	else
		m_title->setText(start.toString("d MMM") + " to " + start.addDays(6).toString("d MMM yyyy"));
	m_grid->setToday(m_rd->dayOf(QDateTime::currentMSecsSinceEpoch()));
	m_grid->setSelected(m_selected);
	m_grid->setCells(m_cells, month ? 7 : 1);
}
