// Reads a file's length through Media Foundation. Usage: probe-test <file> <expectedMs>
#include "../src/media-probe.hpp"

#include <QCoreApplication>
#include <cstdio>
#include <cstdlib>

int main(int argc, char **argv)
{
	QCoreApplication app(argc, argv);
	if (argc < 3) {
		std::printf("usage: probe-test <file> <expectedMs>\n");
		return 2;
	}
	const qint64 ms = MediaProbe::probeBlocking(QString::fromLocal8Bit(argv[1]));
	const qint64 want = std::atoll(argv[2]);
	const bool ok = ms > 0 && std::llabs(ms - want) <= 150;
	std::printf("%s probe %s: %lld ms (expected %lld)\n", ok ? "OK" : "FAIL", argv[1], (long long)ms, (long long)want);
	return ok ? 0 : 1;
}
