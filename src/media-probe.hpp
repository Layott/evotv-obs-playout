#pragma once
// File length through Windows Media Foundation, on a worker thread. No FFmpeg is linked:
// OBS 32 ships avformat-61 and OBS 33 avformat-62, so linking either breaks the other.
#include <QObject>
#include <QString>
#include <functional>

namespace MediaProbe {
// Calls done(durationMs) on the UI thread when finished (guarded by ctx). 0 means unreadable.
void probe(const QString &path, QObject *ctx, std::function<void(qint64)> done);
// Blocking version, for worker threads and tests.
qint64 probeBlocking(const QString &path);
} // namespace MediaProbe
