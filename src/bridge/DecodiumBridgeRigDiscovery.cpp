#include "DecodiumBridge.h"
#include "DecodiumRigDetector.h"
#include <QFutureWatcher>
#include <QtConcurrent/QtConcurrentRun>
#include <limits>

void decodiumBridgeRigDiscoveryLog(const QString& message);

int DecodiumBridge::requestRigDetection()
{
    // Setup, Rig Control and first-run setup may ask for the same scan.
    // Never pass a window, the bridge or a live CAT controller to the worker.
    if (m_rigDetectionPending) return m_rigDetectionId;
    m_rigDetectionPending = true;
    m_rigDetectionId = m_rigDetectionId == std::numeric_limits<int>::max() ? 1 : m_rigDetectionId + 1;
    auto* watcher = new QFutureWatcher<QVariantList>(this);
    connect(watcher, &QFutureWatcher<QVariantList>::finished, this, [this, watcher] {
        watcher->deleteLater();
        m_rigDetectionPending = false;
        if (m_shuttingDown) return;
        auto const candidates = watcher->result();
        decodiumBridgeRigDiscoveryLog(QStringLiteral("rilevamento radio: %1 candidati").arg(candidates.size()));
        emit rigDetectionFinished(m_rigDetectionId, candidates);
    });
    watcher->setFuture(QtConcurrent::run([] { return DecodiumRigDetector::detect(); }));
    return m_rigDetectionId;
}

QVariantList DecodiumBridge::detectConnectedRigs() const
{
    // Delegato a un modulo a se': la rilevazione restituisce solo DATI, cosi'
    // vale per qualunque backend CAT attivo (nativo, Hamlib, OmniRig, TCI).
    QVariantList const candidates = DecodiumRigDetector::detect();
    decodiumBridgeRigDiscoveryLog(QStringLiteral("rilevamento radio: %1 candidati").arg(candidates.size()));
    for (QVariant const& entry : candidates) {
        QVariantMap const candidate = entry.toMap();
        decodiumBridgeRigDiscoveryLog(QStringLiteral("  %1 su %2 (fiducia %3): %4")
                      .arg(candidate.value(QStringLiteral("rigLabel")).toString(),
                           candidate.value(QStringLiteral("catPort")).toString(),
                           candidate.value(QStringLiteral("confidence")).toString(),
                           candidate.value(QStringLiteral("evidence")).toString()));
    }
    return candidates;
}

