#include "DecodiumBridge.h"
#include "DecodiumBridgeDecodeUiFlags.h"
#include "DecodeListModel.h"
#include "Detector/FT8DecodeWorker.hpp"
#include "Detector/PrimeMonitor.hpp"
#include <QCache>
#include <QSet>
#include <memory>
#include <utility>

void DecodiumBridge::initialiseDecodeModels()
{
    const auto invalidatePrime = [] { ++decodium::ft8::primeSession; };
    connect(this, &DecodiumBridge::primeSyncEnabledChanged, this, invalidatePrime);
    connect(this, &DecodiumBridge::modeChanged, this, invalidatePrime);
    connect(this, &DecodiumBridge::frequencyChanged, this, invalidatePrime);
    m_bandActivityModel = new DecodeListModel(this);
    m_bandActivityModel->setObjectName(QStringLiteral("bandActivity"));
    // Both views expose the same filtered and ordered rows. Sharing one model
    // avoids a second asynchronous copy and keeps newly opened views current.
    m_fullSpectrumModel = m_bandActivityModel;
    // The embedded backend mirrors ordinary decodes without onFt8DecodeReady().
    // Observe the shared model after its filters, including rows replaced by a
    // budgeted snapshot. Reordering or re-enriching older rows must not replay
    // slots that have already left Prime Monitor's short attribution window.
    auto const shown = std::make_shared<QCache<QString, QSet<QString>>>(kDecodeListCap);
    auto const recordLegacyRows = [this, shown](int first, int last) {
        if (m_mode != QStringLiteral("FT8") || !usingLegacyBackendForRx()) return;
        for (int row = first; row <= last; ++row) {
            auto const entry = m_bandActivityModel->entry(row);
            if (entry.value(QStringLiteral("mode")).toString() != QStringLiteral("FT8")
                || entry.value(QStringLiteral("isTx")).toBool()
                || entry.value(QStringLiteral("isSeparator")).toBool()) continue;
            bool ok = false;
            int const snr = entry.value(QStringLiteral("db")).toInt(&ok);
            QString const utc = entry.value(QStringLiteral("time")).toString();
            QString const message = entry.value(QStringLiteral("message")).toString();
            if (!ok || utc.isEmpty() || message.isEmpty()) continue;
            auto* texts = shown->object(utc);
            if (!texts) {
                texts = new QSet<QString>;
                shown->insert(utc, texts);
            }
            if (texts->contains(message)) continue;
            texts->insert(message);
            prime_monitor::session.displayed(utc.toStdString(), message.toStdString(), snr);
        }
    };
    connect(m_bandActivityModel, &QAbstractItemModel::rowsInserted, this,
            [recordLegacyRows](QModelIndex const&, int first, int last) { recordLegacyRows(first, last); });
    connect(m_bandActivityModel, &QAbstractItemModel::dataChanged, this,
            [recordLegacyRows](QModelIndex const& first, QModelIndex const& last) {
                recordLegacyRows(first.row(), last.row());
            });
    m_rxDecodeModel = new DecodeListModel(this);
    m_rxDecodeModel->setObjectName(QStringLiteral("signalRx"));
    // Sync dei model dopo ogni decodeListChanged. Auto-throttled dalla
    // fase 1 (emitDecodeListChangedThrottled max 4 emit/sec).
    connect(this, &DecodiumBridge::decodeListChanged, this, [this]() {
        bool const modelAlreadyUpdated = usingLegacyBackendForTx()
            && std::exchange(m_skipNextLegacyBandModelSnapshot, false);
        if (!modelAlreadyUpdated) {
            rebuildBandActivityModel();
        }
        // In legacy mode Signal RX has its own complete, throttled history and
        // emits rxDecodeListChanged. Avoid rebuilding it a second time for each
        // Band Activity early/final/deep pass.
        if (!usingLegacyBackendForTx()) {
            rebuildRxDecodeModel();
        }
    });
    connect(this, &DecodiumBridge::rxDecodeListChanged, this, [this]() {
        bool const modelAlreadyUpdated = usingLegacyBackendForTx()
            && std::exchange(m_skipNextLegacyRxModelSnapshot, false);
        if (!modelAlreadyUpdated) {
            rebuildRxDecodeModel();
        }
    });
    connect(this, &DecodiumBridge::frequencyChanged,
            this, &DecodiumBridge::displayFrequencyChanged);
    connect(this, &DecodiumBridge::txFrequencyChanged,
            this, &DecodiumBridge::displayFrequencyChanged);
    connect(this, &DecodiumBridge::transmittingChanged,
            this, &DecodiumBridge::displayFrequencyChanged);
    connect(this, &DecodiumBridge::tuningChanged,
            this, &DecodiumBridge::displayFrequencyChanged);
    connect(this, &DecodiumBridge::modeChanged,
            this, &DecodiumBridge::displayFrequencyChanged);
    connect(this, &DecodiumBridge::modeChanged, this, [this]() {
        invalidateLegacyDecodeModelDeltaFastPath();
        invalidateDecodeUiPredicateCaches();
        scheduleDecodeUiRefresh(kDecodeUiRefreshBand
                                | kDecodeUiRefreshRx
                                | kDecodeUiRefreshFullSpectrum);
    });
    // RX model dipende anche da dxCall / rxFrequency / callsign / mode.
    connect(this, &DecodiumBridge::dxCallChanged, this, [this]() {
        m_skipNextLegacyRxModelSnapshot = false;
        m_clearedRxDecodeKeys.clear();
        invalidateDecodeUiPredicateCaches();
        rebuildRxDecodeModel();
    });
    // 1.0.266 (fork-only iu8lmc) — RIMOSSA connect rxFrequencyChanged -> rebuildRxDecodeModel.
    // Il filtro Signal RX non dipende piu' dalla frequenza RX (rimosso il match +/-200Hz),
    // quindi un cambio di rxFrequency non richiede piu' alcun rebuild. Evita rebuild
    // inutili ogni volta che l'utente trascina il marker nel waterfall.
    connect(this, &DecodiumBridge::callsignChanged, this, [this]() {
        m_skipNextLegacyRxModelSnapshot = false;
        m_clearedRxDecodeKeys.clear();
        invalidateDecodeUiPredicateCaches();
        rebuildRxDecodeModel();
    });
    connect(this, &DecodiumBridge::settingValueChanged, this,
        [this](QString const& key, QVariant const&) {
            if (key == QStringLiteral("TXMessagesToRX")
                || key == QStringLiteral("Tx2QSO")) {
                rebuildRxDecodeModel();
            }
            if (key == QStringLiteral("FiltersHideWorkedBand")
                || key == QStringLiteral("FiltersHideWorkedToday")
                || key == QStringLiteral("FiltersHideWorkedEver")
                || key == QStringLiteral("FiltersWorkedTodayIncludesYesterday")
                || key == QStringLiteral("HideB4")
                || key == QStringLiteral("HideWorkedBand")
                || key == QStringLiteral("HideToday")
                || key == QStringLiteral("HideWorkedToday")) {
                invalidateLegacyDecodeModelDeltaFastPath();
                invalidateDecodeUiPredicateCaches();
                // 1.0.434: passa per il throttle 500ms (come il path decode
                // normale) invece di rebuildare i 2 model in diretta. La 1.0.432
                // li chiamava sincroni qui, bypassando il coalescing e aggiungendo
                // rebuild durante i burst -> churn. emitDecodeListChangedThrottled
                // -> decodeListChanged -> rebuild di entrambi i model, coalescato.
                emitDecodeListChangedThrottled();
            }
        });

}
