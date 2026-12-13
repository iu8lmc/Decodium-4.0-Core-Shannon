#pragma once
#include <QDateTime>
#include <QSet>
#include <QVariant>

// The file path is shared by the snapshot. Only exported or visible rows
// need a field map and the hexadecimal representation of the fingerprint.
struct QsoLogRow
{
    QString call, grid, band, mode, dateTime;
    QString reportSent, reportReceived, comment;
    QByteArray fingerprint;
    qsizetype exportIndex {0};
    int distanceKm {0};

    QVariantMap toMap(QString const& path) const;
};

struct QsoAppendIndex
{
    QString myGrid;
    QSet<QString> calls;
    QSet<QString> grids;
    bool cleanBoundary {false};
    bool tiedDates {false};
};

struct QsoLogSnapshot
{
    QString path;
    QDateTime modified;
    qint64 size {-1};
    QList<QsoLogRow> rows;
    QVariantMap stats;
    QsoAppendIndex index;
};

// Accumulate either a filtered view or the entire log using the same tie rule.
struct QsoStatistics
{
    QSet<QString> calls;
    QSet<QString> grids;
    int maxDistance {0};
    QString farthestCall;

    void add(QsoLogRow const& row);
    QVariantMap result(qsizetype count) const;
};

QsoLogSnapshot buildQsoLogSnapshot(QString const& path, QString const& myGrid);
bool extendQsoLogSnapshot(QsoLogSnapshot& snapshot, QByteArray const& append, QString const& myGrid);
