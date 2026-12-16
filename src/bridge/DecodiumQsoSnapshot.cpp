#include "DecodiumBridgeQsoCacheInternal.h"
#include "AdifDocumentInternal.h"
#include "DecodiumLogging.hpp"
#include "helper_functions.h"
#include <QCryptographicHash>
#include <QDataStream>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QHash>
#include <algorithm>
#include <utility>

using namespace decodium::adif_document;

QVariantMap QsoLogRow::toMap(QString const& path) const
{
    QVariantMap map {
        {QStringLiteral("call"), call}, {QStringLiteral("grid"), grid},
        {QStringLiteral("band"), band}, {QStringLiteral("mode"), mode},
        {QStringLiteral("dateTime"), dateTime}, {QStringLiteral("reportSent"), reportSent},
        {QStringLiteral("reportReceived"), reportReceived}, {QStringLiteral("comment"), comment},
        {QStringLiteral("exportIndex"), exportIndex}, {QStringLiteral("exportLogPath"), path},
        {QStringLiteral("exportFingerprint"), QString::fromLatin1(fingerprint.toHex())}
    };
    if (distanceKm > 0) map.insert(QStringLiteral("distanceKm"), distanceKm);
    return map;
}

void QsoStatistics::add(QsoLogRow const& row)
{
    if (!row.call.isEmpty()) calls.insert(row.call);
    if (!row.grid.isEmpty()) grids.insert(row.grid);
    if (row.distanceKm > maxDistance) {
        maxDistance = row.distanceKm;
        farthestCall = row.call;
    }
}

QVariantMap QsoStatistics::result(qsizetype count) const
{
    return {{QStringLiteral("totalQsos"), count},
            {QStringLiteral("uniqueCalls"), calls.size()},
            {QStringLiteral("uniqueGrids"), grids.size()},
            {QStringLiteral("maxDistance"), maxDistance},
            {QStringLiteral("farthestCall"), farthestCall}};
}

static QByteArray recordDigest(ParsedAdifRecord const& record)
{
    QByteArray bytes;
    QDataStream stream(&bytes, QIODevice::WriteOnly);
    stream << record.fields;
    return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
}

QString exportRecordFingerprint(ParsedAdifRecord const& record)
{
    return QString::fromLatin1(recordDigest(record).toHex());
}

static QsoLogRow makeRow(ParsedAdifRecord const& record, qsizetype position,
                         QString const& myGrid, QHash<QString, int>& distanceCache)
{
    auto const& fields = record.fields;
    QsoLogRow row;
    row.call = fields.value(QStringLiteral("CALL")).trimmed().toUpper();
    row.grid = fields.value(QStringLiteral("GRIDSQUARE")).trimmed().toUpper();
    row.band = adifBandFromFields(fields);
    row.mode = normalizeAdifModeForDisplay(fields);
    row.dateTime = normalizedAdifDateTime(fields);
    row.reportSent = fields.value(QStringLiteral("RST_SENT")).trimmed().toUpper();
    row.reportReceived = fields.value(QStringLiteral("RST_RCVD")).trimmed().toUpper();
    row.comment = fields.value(QStringLiteral("COMMENT")).trimmed();
    row.exportIndex = position;
    row.fingerprint = recordDigest(record);
    if (!myGrid.isEmpty() && !row.grid.isEmpty()) {
        auto const it = distanceCache.constFind(row.grid);
        if (it != distanceCache.cend()) {
            row.distanceKm = it.value();
        } else {
            row.distanceKm = geo_distance(myGrid, row.grid, 0.0).km;
            distanceCache.insert(row.grid, row.distanceKm);
        }
    }
    return row;
}

static void sortRows(QList<QsoLogRow>& rows)
{
    std::sort(rows.begin(), rows.end(), [](QsoLogRow const& lhs, QsoLogRow const& rhs) {
        return lhs.dateTime > rhs.dateTime;
    });
}

QsoLogSnapshot buildQsoLogSnapshot(QString const& path, QString const& myGrid)
{
    QElapsedTimer timer;
    timer.start();
    QFileInfo const info(path);
    QsoLogSnapshot snapshot;
    snapshot.path = path;
    snapshot.modified = info.exists() ? info.lastModified() : QDateTime();
    snapshot.size = info.exists() ? info.size() : 0;
    snapshot.index.myGrid = myGrid.trimmed().toUpper();
    QHash<QString, int> distanceCache;
    auto& rows = snapshot.rows;
    snapshot.index.cleanBoundary = visitAdifRecords(path, [&](ParsedAdifRecord const& record) {
        rows.append(makeRow(record, rows.size(), snapshot.index.myGrid, distanceCache));
    });
    qint64 const rowsMs = timer.elapsed();
    sortRows(rows);
    qint64 const sortMs = timer.elapsed();
    QsoStatistics stats;
    for (qsizetype i = 0; i < rows.size(); ++i) {
        if (i && rows.at(i).dateTime == rows.at(i - 1).dateTime) snapshot.index.tiedDates = true;
        stats.add(rows.at(i));
    }
    snapshot.stats = stats.result(rows.size());
    snapshot.index.calls = std::move(stats.calls);
    snapshot.index.grids = std::move(stats.grids);

    if (timer.elapsed() > 250) {
        DIAG_INFO(QStringLiteral("QSO log cache built: records=%1 elapsed=%2ms readAndRows=%3ms sort=%4ms finalize=%5ms path=%6")
                      .arg(rows.size()).arg(timer.elapsed()).arg(rowsMs).arg(sortMs - rowsMs)
                      .arg(timer.elapsed() - sortMs).arg(path));
    }
    return snapshot;
}

bool extendQsoLogSnapshot(QsoLogSnapshot& snapshot, QByteArray const& append, QString const& myGrid)
{
    auto& index = snapshot.index;
    if (!index.cleanBoundary || snapshot.rows.size() >= kMaxAdifRecords
        || index.myGrid != myGrid.trimmed().toUpper()
        || !append.trimmed().endsWith("<EOR>") || append.toLower().contains("<eoh>")) {
        return false;
    }
    ParsedAdifRecord record;
    int count = 0;
    bool const complete = visitAdifRecordBytes(append, [&](ParsedAdifRecord const& parsed) {
        record = parsed;
        ++count;
    });
    if (!complete || count != 1) return false;

    QHash<QString, int> distanceCache;
    auto& rows = snapshot.rows;
    auto const entry = makeRow(record, rows.size(), index.myGrid, distanceCache);
    auto const position = std::lower_bound(rows.cbegin(), rows.cend(), entry.dateTime,
        [](QsoLogRow const& row, QString const& dateTime) { return row.dateTime > dateTime; });
    if (index.tiedDates || (position != rows.cend() && position->dateTime == entry.dateTime)) {
        // Equal dates can change order when the input grows. Replay the same
        // sort as a full load, in file order, without re-reading the old data.
        QList<QsoLogRow> ordered;
        ordered.resize(rows.size() + 1);
        for (auto const& row : std::as_const(rows)) {
            if (row.exportIndex < 0 || row.exportIndex >= rows.size()) return false;
            ordered[row.exportIndex] = row;
        }
        ordered.last() = entry;
        sortRows(ordered);
        rows.swap(ordered);
        index.tiedDates = true;
    } else {
        rows.insert(position - rows.cbegin(), entry);
    }

    if (!entry.call.isEmpty()) index.calls.insert(entry.call);
    if (!entry.grid.isEmpty()) index.grids.insert(entry.grid);
    auto& stats = snapshot.stats;
    stats.insert(QStringLiteral("totalQsos"), rows.size());
    stats.insert(QStringLiteral("uniqueCalls"), index.calls.size());
    stats.insert(QStringLiteral("uniqueGrids"), index.grids.size());
    int const previousMax = stats.value(QStringLiteral("maxDistance")).toInt();
    if (entry.distanceKm > previousMax) {
        stats.insert(QStringLiteral("maxDistance"), entry.distanceKm);
        stats.insert(QStringLiteral("farthestCall"), entry.call);
    } else if (previousMax > 0 && (index.tiedDates || entry.distanceKm == previousMax)) {
        for (auto const& row : std::as_const(rows)) {
            if (row.distanceKm == previousMax) {
                stats.insert(QStringLiteral("farthestCall"), row.call);
                break;
            }
        }
    }
    return true;
}
