// Offline replay of captured FT2 worker requests, in their original order.
// This helper is linked only into a test executable, never the application.
#include "Detector/FT2DecodeWorker.hpp"

#include <QCoreApplication>
#include <QDataStream>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>

#include <algorithm>
#include <cstdio>

#ifdef DECODIUM_FT2_LAB_SAMPLE_CLOCK
extern "C" void decodium_lab_set_clock(long long);
#endif

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    if (argc != 2) {
        std::fprintf(stderr, "usage: ft2_ordered_replay CORPUS_DIRECTORY\n");
        return 2;
    }
    QDir const dir(QString::fromLocal8Bit(argv[1]));
    QStringList files = dir.entryList({QStringLiteral("async-*.dat"),
                                       QStringLiteral("sync-*.dat")}, QDir::Files);
    if (files.isEmpty()) {
        std::fprintf(stderr, "empty corpus\n");
        return 2;
    }
    auto sequence = [](QString const &name) {
        bool ok = false;
        int const value = name.section(QLatin1Char('-'), 1)
                                  .section(QLatin1Char('.'), 0, 0).toInt(&ok);
        return ok ? value : -1;
    };
    std::sort(files.begin(), files.end(), [&](QString const &a, QString const &b) {
        return sequence(a) < sequence(b);
    });
    decodium::ft2::FT2DecodeWorker worker;
    worker.setDecodeEnabled(true);
    int index = 0;
    int signalCount = 0;
    auto report = [&](char const *kind, QStringList const &rows) {
        QJsonArray values;
        for (auto const &row : rows) values.append(row);
        QByteArray const json = QJsonDocument(values).toJson(QJsonDocument::Compact);
        std::printf("RESULT %d %s %s\n", index, kind, json.constData());
        ++signalCount;
    };
    QObject::connect(&worker, &decodium::ft2::FT2DecodeWorker::asyncDecodeReady,
                     &worker, [&](QStringList rows) { report("async", rows); });
    QObject::connect(&worker, &decodium::ft2::FT2DecodeWorker::decodeReady,
                     &worker, [&](quint64, QStringList rows) { report("sync", rows); });

    for (QString const &name : files) {
        ++index;
        if (sequence(name) != index) {
            std::fprintf(stderr, "missing or duplicate event %d\n", index);
            return 3;
        }
        QFile file(dir.filePath(name));
        if (!file.open(QIODevice::ReadOnly)) return 4;
        QDataStream in(&file);
        if (name.startsWith(QLatin1String("async-"))) {
            decodium::ft2::AsyncDecodeRequest req;
            in >> req.audio >> req.nutc >> req.nqsoprogress >> req.nfqso
               >> req.nfa >> req.nfb >> req.ndepth >> req.threadCount >> req.ncontest
               >> req.mycall >> req.hiscall >> req.apHashCache
               >> req.ibLo >> req.ibHi >> req.expectF >> req.expectLo >> req.expectHi
               >> req.audioEnd;
            if (in.status() != QDataStream::Ok || !file.atEnd()) return 5;
#ifdef DECODIUM_FT2_LAB_SAMPLE_CLOCK
            if (req.audioEnd >= 0) decodium_lab_set_clock(req.audioEnd / 12);
#endif
            worker.decodeAsync(req);
        } else {
            decodium::ft2::DecodeRequest req;
            in >> req.audio >> req.nutc >> req.nqsoprogress >> req.nfqso
               >> req.nfa >> req.nfb >> req.ndepth >> req.threadCount >> req.ncontest
               >> req.mycall >> req.hiscall >> req.apHashCache >> req.serial;
            if (in.status() != QDataStream::Ok || !file.atEnd()) return 6;
            worker.markLatestDecodeSerial(req.serial);
            worker.decode(req);
        }
    }
    std::printf("FINISHED requests=%d signals=%d\n", index, signalCount);
    return signalCount == index ? 0 : 7;
}
