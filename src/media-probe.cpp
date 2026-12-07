#include "media-probe.hpp"

#include <QDir>
#include <QPointer>
#include <QThreadPool>

#ifdef _WIN32
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <propvarutil.h>
#endif

namespace MediaProbe {

qint64 probeBlocking(const QString &path)
{
#ifdef _WIN32
	const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
	const bool coInit = SUCCEEDED(co);
	qint64 ms = 0;
	if (SUCCEEDED(MFStartup(MF_VERSION, MFSTARTUP_LITE))) {
		IMFSourceReader *reader = nullptr;
		const std::wstring w = QDir::toNativeSeparators(path).toStdWString();
		if (SUCCEEDED(MFCreateSourceReaderFromURL(w.c_str(), nullptr, &reader)) && reader) {
			PROPVARIANT var;
			PropVariantInit(&var);
			if (SUCCEEDED(reader->GetPresentationAttribute(MF_SOURCE_READER_MEDIASOURCE, MF_PD_DURATION,
								       &var)) &&
			    var.vt == VT_UI8) {
				ms = static_cast<qint64>(var.uhVal.QuadPart / 10000ULL); // 100 ns units
			}
			PropVariantClear(&var);
			reader->Release();
		}
		MFShutdown();
	}
	if (coInit)
		CoUninitialize();
	return ms;
#else
	Q_UNUSED(path);
	return 0;
#endif
}

void probe(const QString &path, QObject *ctx, std::function<void(qint64)> done)
{
	QPointer<QObject> guard(ctx);
	QThreadPool::globalInstance()->start([path, guard, done]() {
		const qint64 ms = probeBlocking(path);
		if (!guard)
			return;
		QMetaObject::invokeMethod(
			guard.data(), [guard, done, ms]() {
				if (guard)
					done(ms);
			},
			Qt::QueuedConnection);
	});
}

} // namespace MediaProbe
