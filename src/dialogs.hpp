#pragma once
// Dialogs of the EVO TV Playout dock. They only collect input; the Rundown does the writing.
#include <QCheckBox>
#include <QComboBox>
#include <QDateEdit>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QRadioButton>
#include <QSpinBox>
#include <QButtonGroup>
#include <QTableWidget>
#include <QTimeEdit>
#include <optional>

#include "rundown.hpp"
#include "settings.hpp"

QStringList liveSceneNames(); // OBS scenes, minus our own playout scene
QString formatLength(qint64 ms);
QTime msToTime(qint64 ms);     // hh:mm:ss for a time edit (whole hours above 23 are cut off)
qint64 timeToMs(const QTime &t);
// "Airs 14:00:00 to 14:30:00", with the day when it is not `day`. Times in the rundown's zone.
QString airsText(const Rundown *rd, qint64 startMs, qint64 endMs, const QDate &day);

// One file picked in the Add files dialog, with its in and out points.
struct FileEntry {
	QString path;
	qint64 fileLengthMs = 0; // 0 = not read yet or unreadable
	qint64 inMs = 0;
	qint64 outMs = 0;        // 0 = to the end of the file
	qint64 playLenMs() const
	{
		const qint64 out = outMs > 0 ? outMs : fileLengthMs;
		return out > inMs ? out - inMs : 0;
	}
};

class ItemDialog : public QDialog {
	Q_OBJECT
public:
	ItemDialog(Rundown *rd, const Item &item, bool isNew, QWidget *parent = nullptr);
	Item result() const;

private slots:
	void browse();
	void kindChanged();
	void inOutChanged();   // the operator changed In or Out: the length follows
	void updateAirs();     // recompute the "Airs ... to ..." line and the overlap warning

private:
	void probeFile(const QString &path);
	Rundown *m_rd;
	Item m_item;
	QTimeEdit *m_in = nullptr, *m_out = nullptr;
	QLabel *m_fileLen = nullptr, *m_airs = nullptr, *m_warn = nullptr;
	bool m_setting = false;
	QComboBox *m_kind;
	QLineEdit *m_title, *m_subtitle, *m_path;
	QPushButton *m_browse;
	QComboBox *m_scene;
	QDateEdit *m_day;
	QTimeEdit *m_start, *m_length;
	QLabel *m_hint;
	QWidget *m_pathRow;
	QFormLayout *m_form;
};

class AddFilesDialog : public QDialog {
	Q_OBJECT
public:
	AddFilesDialog(Rundown *rd, const QDate &day, std::optional<qint64> afterSelectedEnd,
		       std::optional<qint64> afterLastEnd, const QStringList &initial, QWidget *parent = nullptr);
	QList<FileEntry> entries() const { return m_entries; }
	qint64 startMs() const;

private slots:
	void pick();
	void recompute(); // every row's length and air times, instantly

private:
	void addPaths(const QStringList &paths);
	Rundown *m_rd;
	QDate m_day;
	std::optional<qint64> m_selEnd, m_lastEnd;
	QList<FileEntry> m_entries;
	QTableWidget *m_table;
	bool m_building = false;
	QComboBox *m_mode;
	QTimeEdit *m_time;
	QPushButton *m_ok = nullptr;
	class QTimer *m_wait = nullptr;
	bool m_waitOver = false; // a read that never ends must not keep the dialog from being closed with OK
};

// Copy day (range=false) and Copy time range (range=true).
class CopyDialog : public QDialog {
	Q_OBJECT
public:
	CopyDialog(Rundown *rd, const QDate &sourceDay, bool range, QWidget *parent = nullptr);
	QList<QDate> targets() const;
	Rundown::CopyMode mode() const;
	QTime from() const;
	QTime to() const;
	std::optional<QTime> targetStart() const;

private slots:
	void updateSummary();

private:
	Rundown *m_rd;
	QDate m_source;
	bool m_range;
	QTimeEdit *m_from = nullptr, *m_to = nullptr, *m_newStart = nullptr;
	QCheckBox *m_useNewStart = nullptr;
	QDateEdit *m_first, *m_last;
	QCheckBox *m_dow[7];
	QRadioButton *m_replace, *m_add;
	QRadioButton *m_pickRange = nullptr, *m_repeat = nullptr;
	QSpinBox *m_every = nullptr;
	QDateEdit *m_until = nullptr;
	QLabel *m_summary;
	void modeChanged();
};

// Copy week: a 7 day block starting on a chosen day, onto the following weeks.
class CopyWeekDialog : public QDialog {
	Q_OBJECT
public:
	CopyWeekDialog(Rundown *rd, const QDate &startDay, QWidget *parent = nullptr);
	QDate blockStart() const;
	QList<QDate> targets() const; // start days of the target blocks
	Rundown::CopyMode mode() const;

private slots:
	void updateSummary();

private:
	Rundown *m_rd;
	QDateEdit *m_start, *m_until;
	QRadioButton *m_count, *m_untilRadio, *m_replace, *m_add;
	QSpinBox *m_weeks;
	QLabel *m_block, *m_summary;
	QDialogButtonBox *m_buttons;
};

// Copy month: a calendar month onto the following months, same dates or same weekdays.
class CopyMonthDialog : public QDialog {
	Q_OBJECT
public:
	CopyMonthDialog(Rundown *rd, const QDate &anyDayOfMonth, QWidget *parent = nullptr);
	QDate sourceMonth() const;
	QList<QDate> targets() const; // first day of each target month
	MonthAlign align() const;
	Rundown::CopyMode mode() const;

private slots:
	void updateSummary();

private:
	Rundown *m_rd;
	QDateEdit *m_month;
	QSpinBox *m_months;
	QRadioButton *m_dates, *m_weekdays, *m_replace, *m_add;
	QLabel *m_info, *m_summary;
	QDialogButtonBox *m_buttons;
};

// Text for the result of a month copy: how many items, and the skipped days listed.
QString monthCopyReport(const CopyReport &rep, int months);

// Add or edit one destination (a website that follows docs/PLAYOUT-API.md). The key field is write only:
// it never shows the saved key, only its last 4 characters.
class QNetworkAccessManager;
class DestinationDialog : public QDialog {
	Q_OBJECT
public:
	DestinationDialog(const Destination &d, QWidget *parent = nullptr);
	Destination result() const { return m_dest; }
	void accept() override;

private slots:
	void testConnection();

private:
	Destination m_dest;
	QLineEdit *m_name, *m_url, *m_key, *m_stream;
	QCheckBox *m_enabled, *m_schedule, *m_now, *m_library, *m_sync;
	QSpinBox *m_days;
	QStringList m_scopes; // from the last Test connection
	QLabel *m_result;
	QPushButton *m_test;
	QNetworkAccessManager *m_net;
	quint64 m_testGen = 0;
};

class SettingsDialog : public QDialog {
	Q_OBJECT
public:
	SettingsDialog(Settings &settings, QWidget *parent = nullptr);
	void apply(Settings &settings) const;

private slots:
	void browse();
	void browseXmltv();
	void addDest();
	void editDest();
	void removeDest();
	void addFolder();
	void removeFolder();

private:
	void fillDests();
	void fillFolders();
	QListWidget *m_folderList = nullptr;
	QList<Sync::SharedFolder> m_folders;
	QLineEdit *m_filler, *m_fillerTitle, *m_xmlFolder, *m_xmlChannel;
	QCheckBox *m_restart, *m_startup, *m_xmlOn;
	QSpinBox *m_xmlDays;
	QListWidget *m_destList;
	QList<Destination> m_dests;
};
