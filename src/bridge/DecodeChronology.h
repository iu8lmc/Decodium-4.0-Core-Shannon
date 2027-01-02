#pragma once
#include <QDateTime>
#include <QVariant>
qint64 decodiumBridgeDecodeDisplaySortMsecs(QVariantMap const&, QDateTime const&);
void sortDecodeEntriesChronologically(QVariantList&);
QString decodeDisplayFrequencyKey(QString const& freq, QString const& mode);
// A printed UTC token drops fractions. The FT4 boundary at :07.500, for
// example, appears as :07 and belongs to the slot starting in that second.
inline qint64 decodeSlotForUtcSecond(qint64 seconds, int periodMs)
{
    return (seconds * 1000 + 999) / periodMs;
}
void decodiumBridgeNormalizeDecodeEntries(QVariantList&, int, QString const&);
