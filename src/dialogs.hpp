#pragma once
// Dialogs of the EVO TV Playout dock. They only collect input; the Rundown does the writing.
#include <QCheckBox>
#include <QComboBox>
#include <QDateEdit>
#include <QDialog>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QRadioButton>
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
	QLabel *m_summary;
};

class SettingsDialog : public QDialog {
	Q_OBJECT
public:
	SettingsDialog(Settings &settings, QWidget *parent = nullptr);
	void apply(Settings &settings) const;

private slots:
	void browse();

private:
	QLineEdit *m_filler, *m_fillerTitle, *m_api, *m_stream, *m_secret;
	QCheckBox *m_report;
	bool m_hadSecret;
};
