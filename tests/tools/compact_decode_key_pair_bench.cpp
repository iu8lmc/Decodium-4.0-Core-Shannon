// Link src/bridge/CompactDecodeKeySet.cpp for the current implementation.
// Isolated benchmark for two identical historical-key sets. Build once
// against the baseline header and once against the candidate header; define
// DECODIUM_BENCH_PAIRED only for the candidate. Times are not app-wide CPU.
#include "src/bridge/CompactDecodeKeySet.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QVector>
#include <cstdio>
#ifdef Q_OS_UNIX
#include <sys/resource.h>
#endif

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    CompactDecodeKeySet left;
    CompactDecodeKeySet right;
    QVector<QString> keys;
    keys.reserve(200000);
    for (int i = 0; i < 200000; ++i)
        keys.append(QStringLiteral("%1|%2|CQ W1XYZ FN31|0")
                        .arg(i / 20, 6, 10, QChar('0')).arg(500 + i % 20));
    QElapsedTimer timer;
    timer.start();
    for (auto const &key : keys) {
#ifdef DECODIUM_BENCH_PAIRED
        CompactDecodeKeySet::insertPair(left, key, right, key);
#else
        left.insert(key);
        right.insert(key);
#endif
    }
    auto const insertionNs = timer.nsecsElapsed();
    int hits = 0;
    timer.restart();
    for (int pass = 0; pass < 4; ++pass) {
        for (int i = 0; i < keys.size(); ++i) {
            QString key = keys[i];
            if (i & 1) key += QLatin1Char('!');
            hits += left.contains(key);
            hits += right.contains(key);
        }
    }
    auto const lookupNs = timer.nsecsElapsed();
    if (left.size() != 200000 || right.size() != 200000 || hits != 800000)
        return 2;
#ifdef Q_OS_UNIX
    rusage usage {};
    getrusage(RUSAGE_SELF, &usage);
    std::printf("hits=%d insert_ms=%.3f lookup_ms=%.3f maxrss_native=%lld\n", hits,
                insertionNs / 1e6, lookupNs / 1e6, static_cast<long long>(usage.ru_maxrss));
#else
    std::printf("hits=%d insert_ms=%.3f lookup_ms=%.3f\n", hits,
                insertionNs / 1e6, lookupNs / 1e6);
#endif
}
