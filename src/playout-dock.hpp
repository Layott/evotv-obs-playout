#pragma once
#include <QPushButton>
#include <QTableWidget>
#include <QTimer>
#include <QWidget>
#include <QDateEdit>
#include <QLabel>
#include <QHash>

#include "rundown.hpp"

struct Settings;
class PlayoutEngine;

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
	PlayoutDock(Rundown *rd, Settings *settings, PlayoutEngine *engine, QWidget *parent = nullptr);
	void openSettings();

signals:
	void settingsChanged();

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
	void clearDay();

private:
	QString selectedId() const;
	QStringList selectedIds() const;
	void addFiles(const QStringList &files, qint64 startMs);
	void setDay(const QDate &d);
	bool fileExists(const QString &path);

	Rundown *m_rd;
	Settings *m_settings;
	PlayoutEngine *m_engine;
	QDate m_day;
	DropTable *m_table;
	QLabel *m_onAir, *m_next, *m_zone, *m_hint;
	QPushButton *m_auto;
	QDateEdit *m_dateEdit;
	QTimer m_clock;
	int m_tickCount = 0;
	QHash<QString, bool> m_exists;
	bool m_building = false;
};
