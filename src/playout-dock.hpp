#pragma once
#include <QPushButton>
#include <QTableWidget>
#include <QTimer>
#include <QWidget>
#include <QDateEdit>
#include <QLabel>
#include <QHash>
#include <QTabWidget>

#include "rundown.hpp"
#include "publisher.hpp"

struct Settings;
class PlayoutEngine;
class ClockCheck;
class CalendarView;
class Updater;

class DropTable : public QTableWidget {
	Q_OBJECT
public:
	using QTableWidget::QTableWidget;
signals:
	void filesDropped(const QStringList &files);

protected:
	void dragEnterEvent(QDragEnterEvent *e) override;
	void dragMoveEvent(QDragMoveEvent *e) override;
	void dropEvent(QDropEvent *e) override;
};

class PlayoutDock : public QWidget {
	Q_OBJECT
public:
	PlayoutDock(Rundown *rd, Settings *settings, PlayoutEngine *engine, ClockCheck *clock, PublishStatus *status, Updater *updater,
		    QWidget *parent = nullptr);
	void openSettings();
	QTabWidget *tabs() const { return m_tabs; }
	CalendarView *weekView() const { return m_week; }
	CalendarView *monthView() const { return m_month; }

signals:
	void settingsChanged();
	void gapMinutesChanged(); // the calendar threshold was changed: save the settings

private slots:
	void rebuild();
	void refreshStates();
	void editSelected();
	void addFilesDialog();
	void addLive();
	void deleteSelected();
	void chain();
	void copyDay();
	void copyRange();
	void copyWeek();
	void copyMonth();
	void refreshClock();
	void refreshPublish();
	void refreshUpdate();
	void clearDay();

private:
	QString selectedId() const;
	QStringList selectedIds() const;
	void addFiles(const QStringList &initial);
	void setDay(const QDate &d);
	bool fileExists(const QString &path);

	Rundown *m_rd;
	Settings *m_settings;
	PlayoutEngine *m_engine;
	QDate m_day;
	QDate m_today; // the date last seen, so a list showing today moves on at midnight
	DropTable *m_table;
	QLabel *m_onAir, *m_next, *m_zone, *m_hint, *m_clockWarn, *m_publish;
	PublishStatus *m_status;
	ClockCheck *m_clockCk;
	Updater *m_updater;
	QLabel *m_updateText;
	QPushButton *m_updateBtn;
	QTabWidget *m_tabs;
	CalendarView *m_week, *m_month;
	QPushButton *m_auto;
	QDateEdit *m_dateEdit;
	QTimer m_clock;
	int m_tickCount = 0;
	QHash<QString, bool> m_exists;
	bool m_building = false;
};
