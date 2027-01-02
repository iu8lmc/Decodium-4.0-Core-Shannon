#pragma once

#include <QString>
#include <QVariantList>
#include <QVariantMap>

namespace decodium {

// Work for an already validated, deduplicated native decode. Presentation
// filters control the displays, not whether a received call can raise an alert.
struct NativeDecodeSecondaryWork {
    QVariantMap entry;
    QString rawRow;
    quint64 serial {0};
    QString key;
    bool publishPsk {false};
    bool updateActiveStation {false};
    bool updateWorldMap {false};
    bool sendUdp {false};
    bool playAlert {false};
    bool reportDecodeTiming {false};

    // PSK Reporter and UDP can replay a stored row after its worker serial
    // has been retired, so the restriction must travel with the row. A message
    // recognised from memory was not read either, whichever pass has found it.
    static bool isListOnly(const QVariantMap& entry)
    {
        return entry.value(QStringLiteral("ft8ListOnly")).toBool()
            || entry.value(QStringLiteral("recognised")).toBool();
    }

    // List-only rows are remembered apart: a row that has only been shown must
    // not make the ordinary decode of the same transmission a duplicate.
    static QString dedupKey(const QString& key, bool listOnly)
    {
        return listOnly && !key.isEmpty() ? QLatin1Char('*') + key : key;
    }

    // The decoders put a question mark at the end of a message they are not sure of.
    static bool isDoubtful(const QString& message)
    {
        return message.trimmed().endsWith(QLatin1String(" ?"));
    }

    static QString withoutDoubt(const QString& message)
    {
        QString const text = message.simplified();
        return isDoubtful(text) ? text.chopped(2) : text;
    }

    // The ordinary decode of a row that was only shown, or the clean one of a
    // doubtful row: the row takes its place, instead of getting a second copy
    // below it. False when the row is not among the newest ones.
    static bool promote(QVariantList& rows, const QVariantMap& entry, int toleranceHz, qint64 toleranceMs)
    {
        static constexpr qsizetype kNewestRows = 500;
        QString const text = entry.value(QStringLiteral("message")).toString();
        QString const message = withoutDoubt(text);
        int const hz = entry.value(QStringLiteral("freq")).toInt();
        qint64 const ms = entry.value(QStringLiteral("timestamp")).toLongLong();
        qsizetype const first = qMax<qsizetype>(0, rows.size() - kNewestRows);
        for (qsizetype i = rows.size() - 1; i >= first; --i) {
            QVariantMap row = rows.at(i).toMap();
            if (qAbs(row.value(QStringLiteral("freq")).toInt() - hz) > toleranceHz
                || qAbs(row.value(QStringLiteral("timestamp")).toLongLong() - ms) > toleranceMs
                || withoutDoubt(row.value(QStringLiteral("message")).toString()) != message) {
                continue;
            }
            if (isListOnly(row)
                || (isDoubtful(row.value(QStringLiteral("message")).toString()) && !isDoubtful(text))) {
                row.insert(entry);   // the filters have just accepted these values
                if (!isListOnly(entry)) row.remove(QStringLiteral("ft8ListOnly"));
                rows[i] = row;
            }
            return true;
        }
        return false;
    }

    void route(bool visible, bool deepInTxListOnly)
    {
        bool const listOnly = deepInTxListOnly || isListOnly(entry);
        bool const resolved = !entry.value(QStringLiteral("hasUnresolvedPeer")).toBool();
        publishPsk = !listOnly && resolved;
        updateActiveStation = visible && publishPsk && entry.value(QStringLiteral("isCQ")).toBool();
        updateWorldMap = visible;
        sendUdp = visible && !listOnly;
        playAlert = !listOnly;
        reportDecodeTiming = visible && !listOnly;
    }

    bool hasWork() const
    {
        return publishPsk || updateActiveStation || updateWorldMap
            || sendUdp || playAlert || reportDecodeTiming;
    }
};

} // namespace decodium
