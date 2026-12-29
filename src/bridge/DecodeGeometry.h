#pragma once

#include "Sequencer/MessageTokenRules.hpp"
#include "helper_functions.h"

#include <QVariantMap>

namespace decodium::decode_geometry {

struct Geometry {
    double distanceKm = -1.0;
    double bearing = -1.0;
};

// In TO FROM GRID the locator belongs to FROM, including replies to us.
// Only use a locator from this decode, never a station or DXCC estimate.
inline Geometry received(bool localTx, QString const& localBase, QString const& sender,
                         QString const& localGrid, QString const& senderGrid)
{
    if (localTx || senderGrid.isEmpty() || sender.isEmpty()
        || (!localBase.isEmpty() && seq::normalizedBaseCall(sender) == localBase)
        || !seq::isGridTokenStrict(senderGrid) || !seq::isGridTokenStrict(localGrid))
        return {};

    double myLon, myLat, dxLon, dxLat;
    if (!grid2deg(localGrid, myLon, myLat) || !grid2deg(senderGrid, dxLon, dxLat))
        return {};
    Geometry result;
    result.distanceKm = azdist(myLat, myLon, dxLat, dxLon, result.bearing);
    return result;
}

// Use the bridge's original selfEntry decision rather than parsing the
// message again. A visible distance must not change weak-signal filtering.
inline void write(QVariantMap& entry, Geometry const& geometry, bool selfEntry)
{
    entry[QStringLiteral("dxBearing")] = geometry.bearing;
    entry[QStringLiteral("dxDistance")] = geometry.distanceKm;
    if (selfEntry && geometry.distanceKm >= 0)
        entry.insert(QStringLiteral("dxDistanceDisplayOnly"), true);
    else
        entry.remove(QStringLiteral("dxDistanceDisplayOnly"));
}

inline double filterDistance(QVariantMap const& entry, bool& ok)
{
    double const km = entry.value(QStringLiteral("dxDistance")).toDouble(&ok);
    return km > 0 && entry.value(QStringLiteral("dxDistanceDisplayOnly")).toBool() ? -1.0 : km;
}

} // namespace decodium::decode_geometry
