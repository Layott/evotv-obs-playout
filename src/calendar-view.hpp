#pragma once
// Calendar views of the rundown: a month grid and a week grid. Each day is a filled cell (no grid
// lines): item count, first start and last end, gaps over the threshold, overlap and missing-file
// warnings. Click a day to open it in the day list. Reads the Rundown only.
#include <QDate>
#include <QHash>
#include <QList>
#include <QSpinBox>
#include <QTimer>
#include <QWidget>

#include "rundown.hpp"

struct Settings;
class QLabel;

struct CalendarCell {
	QDate date;
	bool inRange = true; // false for the days of the neighbouring months shown in a month grid
	DaySummary sum;
	int missingFiles = 0;
	QStringList itemLines; // "08:00 Title", week view only
};

class CalendarGrid : public QWidget {
	Q_OBJECT
public:
	enum class Mode { Month, Week };
	CalendarGrid(Rundown *rd, Mode mode, QWidget *parent = nullptr);

	void setCells(const QList<CalendarCell> &cells, int columns) ;
	void setToday(const QDate &d) { m_today = d; update(); }
	void setSelected(const QDate &d) { m_selected = d; update(); }
	QRect cellRect(int index) const;
	QString tooltipFor(const CalendarCell &c) const;
	int cellAt(const QPoint &p) const;
	QSize sizeHint() const override { return {420, m_mode == Mode::Month ? 300 : 260}; }

signals:
	void dayClicked(const QDate &day);

protected:
	void paintEvent(QPaintEvent *) override;
	void mousePressEvent(QMouseEvent *e) override;
	void mouseMoveEvent(QMouseEvent *e) override;
	void leaveEvent(QEvent *) override;
	bool event(QEvent *e) override;

private:
	Rundown *m_rd;
	Mode m_mode;
	QList<CalendarCell> m_cells;
	int m_cols = 7;
	QDate m_today, m_selected;
	int m_hover = -1;
	int headerHeight() const;
};

class CalendarView : public QWidget {
	Q_OBJECT
public:
	CalendarView(Rundown *rd, Settings *settings, CalendarGrid::Mode mode, QWidget *parent = nullptr);
	void setSelectedDay(const QDate &d);
	void refresh();               // rebuild the cells from the rundown
	void refreshFiles();          // the timer: also re-check that the files exist
	void showDay(const QDate &d); // move the view so that d is visible
	QList<CalendarCell> cells() const { return m_cells; } // for the tests and the screenshots

signals:
	void dayChosen(const QDate &day);
	void gapMinutesChanged();

private:
	void step(int dir);
	QDate rangeStart() const; // first day of the grid
	Rundown *m_rd;
	Settings *m_settings;
	CalendarGrid::Mode m_mode;
	CalendarGrid *m_grid;
	QLabel *m_title;
	QSpinBox *m_gap;
	QDate m_anchor;
	QDate m_selected;
	QList<CalendarCell> m_cells;
	QHash<QString, bool> m_exists;
	QTimer m_timer;
	bool m_syncingGap = false;
public:
	void syncGapFromSettings();
};
