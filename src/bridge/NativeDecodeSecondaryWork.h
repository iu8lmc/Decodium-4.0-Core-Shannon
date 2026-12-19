#pragma once

#include <QString>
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
    // has been retired, so the restriction must travel with the row.
    static bool isListOnly(const QVariantMap& entry)
    {
        return entry.value(QStringLiteral("ft8ListOnly")).toBool();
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
